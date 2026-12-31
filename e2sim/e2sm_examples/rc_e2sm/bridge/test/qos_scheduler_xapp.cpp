// End-to-end "monitor -> decide -> control" xApp: subscribes to E2SM-KPM
// Style 2 (per-UE non-GBR delay/PDR/QFI) for one UE, decodes each real RIC
// Indication as it arrives, computes a simple PRB-quota policy from those
// live values, and sends it as a RIC CONTROL request (E2SM-RC Style 2/
// Action 6) whenever the computed policy changes meaningfully -- closing
// the loop with real data instead of the fixed test values earlier
// harnesses used.
//
// Plays the RIC's SCTP-server role, same as fake_ric_control_client.cpp
// (the E2 Node always dials out as client -- see that file's header
// comment for why). Extends it with a real RICsubscriptionRequest (via the
// new generate_e2apv1_subscription_request_parameterized +
// kpm_bridge_encode_action_definition_style2) and a receive loop that
// dispatches by procedureCode: RIC Indications feed the decision policy;
// RIC Control responses are just logged.
//
// Policy in decidePolicy() below is deliberately simple/illustrative -- the
// point of this harness is proving the live E2E loop works with real KPIs,
// not delivering a tuned RRM algorithm. See Simu5G/doc/fixes for the
// session this closes out.

// All C++ standard library headers must be included before rc_bridge.h/
// kpm_bridge.h/e2sim_sctp.hpp: those transitively pull in e2sim_defs.h,
// whose `#define min(a, b) ...` macro corrupts std::min/std::max/std::copy
// declarations inside STL headers (<algorithm> especially) if parsed after
// the macro is defined (same issue already worked around in
// e2ap_message_handler.cpp and fake_ric_control_client.cpp -- this file
// hit it again via <algorithm>, not just <vector>).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "kpm_bridge.h"
#include "rc_bridge.h"

extern "C" {
#include "asn_application.h"
#include "e2ap_asn1c_codec.h"
#include "E2AP-PDU.h"
#include "InitiatingMessage.h"
#include "SuccessfulOutcome.h"
#include "UnsuccessfulOutcome.h"
#include "ProtocolIE-Field.h"
#include "RICcontrolAcknowledge.h"
#include "RICcontrolFailure.h"
#include "RICsubscriptionResponse.h"
#include "RICindication.h"
#include "Cause.h"
}

// e2sim_defs.h (pulled in above) #defines a function-like `min` macro,
// which textually mangles any later `std::min(...)` call (the preprocessor
// matches the bare `min(` token regardless of the `std::` qualifier). Not
// needed here -- undefine it before decidePolicy() below uses std::min.
#undef min

#include <e2sim_sctp.hpp>
#include <encode_e2apv1.hpp>

namespace {

bool encode_pdu(E2AP_PDU_t *pdu, sctp_buffer_t &out) {
  asn_enc_rval_t er =
      asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu, out.buffer, sizeof(out.buffer));
  if (er.encoded < 0) {
    fprintf(stderr, "[qos-xapp] FAILED to encode E2AP PDU\n");
    return false;
  }
  out.len = (int)er.encoded;
  return true;
}

E2AP_PDU_t *decode_pdu(sctp_buffer_t &in) {
  auto *pdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  asn_dec_rval_t dr = asn_decode(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, (void **)&pdu, in.buffer,
                                  (size_t)in.len);
  if (dr.code != RC_OK) {
    fprintf(stderr, "[qos-xapp] FAILED to decode incoming E2AP PDU (code=%d, consumed=%zu)\n", dr.code, dr.consumed);
    ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, pdu);
    return nullptr;
  }
  return pdu;
}

// Illustrative policy, not a validated RRM algorithm: penalizes maxPrbRatio
// linearly as delay/PDR worsen. delay in ms, pdr in ppm (this project's
// "PDR" is actually a discard/drop rate -- higher is worse, see
// BaseStationStatsCollector::add_dl_nongbr_pdr_cell_perUser).
int decidePolicy(long dlDelayMs, long ulDelayMs, long dlPdrPpm, long ulPdrPpm) {
  long delay = std::max(dlDelayMs, ulDelayMs);
  long pdr = std::max(dlPdrPpm, ulPdrPpm);
  int penalty = (int)(delay / 5) + (int)(pdr / 20000);  // ~100ms delay -> -20; ~20% pdr -> -10
  int maxPrbRatio = 100 - penalty;
  return std::min(100, std::max(10, maxPrbRatio));
}

void sendControlRequest(int client_fd, long macNodeId, long ranFunctionIdRc, int maxPrbRatio) {
  uint8_t *headerBuf = nullptr, *messageBuf = nullptr;
  long headerLen = 0, messageLen = 0;
  // min/dedicated are decoded but not enforced by RicManagedScheduler
  // today (see Simu5G/doc/fixes/2026-08-25-e2-ric-control.md) -- send 0 for
  // both, only maxPrbRatio actually has an effect.
  if (!rc_bridge_encode_control_request_style2(macNodeId, /*min=*/0, maxPrbRatio, /*dedicated=*/0, &headerBuf,
                                                &headerLen, &messageBuf, &messageLen)) {
    fprintf(stderr, "[qos-xapp] FAILED to encode E2SM-RC control payload\n");
    return;
  }

  auto *pdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  encoding::generate_e2apv1_control_request_parameterized(pdu, /*reqRequestorId=*/1001, /*reqInstanceId=*/1,
                                                            ranFunctionIdRc, headerBuf, (int)headerLen, messageBuf,
                                                            (int)messageLen, /*has_ack_request=*/false,
                                                            /*ack_request=*/0);
  sctp_buffer_t buf{};
  if (encode_pdu(pdu, buf)) {
    sctp_send_data(client_fd, buf);
    printf("[qos-xapp] sent RICcontrolRequest: macNodeId=%ld maxPrbRatio=%d (%d bytes)\n", macNodeId, maxPrbRatio,
           buf.len);
  }
}

}  // namespace

int main(int argc, char **argv) {
  const char *ricIp = argc > 1 ? argv[1] : "127.0.0.1";
  const int ricPort = argc > 2 ? atoi(argv[2]) : 36421;
  const long macNodeId = argc > 3 ? atol(argv[3]) : 2049;
  const int maxIndications = argc > 4 ? atoi(argv[4]) : 60;

  const long kRanFunctionIdKpm = 2;  // E2AgentApp::ranFunctionId_ (E2AgentApp.h)
  const long kRanFunctionIdRc = 3;   // E2AgentApp::ranFunctionIdRc_ (E2AgentApp.h)
  const long kRicActionId = 2;       // arbitrary, echoed back by the E2 Node as-is

  printf("[qos-xapp] listening on %s:%d (macNodeId=%ld, maxIndications=%d)\n", ricIp, ricPort, macNodeId,
         maxIndications);

  int server_fd = sctp_start_server(ricIp, ricPort);
  if (server_fd < 0) {
    fprintf(stderr, "[qos-xapp] FAILED to start SCTP server\n");
    return 1;
  }

  printf("[qos-xapp] waiting for E2 Node to connect...\n");
  int client_fd = sctp_accept_connection(ricIp, server_fd);
  if (client_fd < 0) {
    fprintf(stderr, "[qos-xapp] FAILED to accept connection\n");
    return 1;
  }
  printf("[qos-xapp] E2 Node connected (fd=%d)\n", client_fd);

  // ---- 1. Receive E2setupRequest, reply with E2setupResponse ----
  sctp_buffer_t setupReqBuf{};
  if (sctp_receive_data(client_fd, setupReqBuf) <= 0) {
    fprintf(stderr, "[qos-xapp] FAILED to receive E2setupRequest\n");
    return 1;
  }
  E2AP_PDU_t *setupReqPdu = decode_pdu(setupReqBuf);
  if (setupReqPdu == nullptr) return 1;
  printf("[qos-xapp] received E2setupRequest\n");
  ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, setupReqPdu);

  auto *setupRespPdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  encoding::generate_e2apv1_setup_response(setupRespPdu);
  sctp_buffer_t setupRespBuf{};
  if (!encode_pdu(setupRespPdu, setupRespBuf)) return 1;
  sctp_send_data(client_fd, setupRespBuf);
  printf("[qos-xapp] sent E2setupResponse (%d bytes)\n", setupRespBuf.len);

  // ---- 2. Subscribe to E2SM-KPM Style 2 for macNodeId ----
  uint8_t *actionDefBuf = nullptr;
  long actionDefLen = kpm_bridge_encode_action_definition_style2(macNodeId, &actionDefBuf);
  if (actionDefLen < 0) {
    fprintf(stderr, "[qos-xapp] FAILED to encode Style 2 ActionDefinition\n");
    return 1;
  }
  // RICeventTriggerDefinition is an opaque OCTET STRING as far as E2AP
  // itself is concerned; E2AgentApp::onSubscriptionRequest never inspects
  // its content (only ricActionDefinition), so a small placeholder is
  // enough here.
  uint8_t eventTrigger[] = "periodic";
  auto *subReqPdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  encoding::generate_e2apv1_subscription_request_parameterized(
      subReqPdu, /*reqRequestorId=*/1001, /*reqInstanceId=*/1, kRanFunctionIdKpm, kRicActionId, eventTrigger,
      (int)sizeof(eventTrigger), actionDefBuf, (int)actionDefLen);
  sctp_buffer_t subReqBuf{};
  if (!encode_pdu(subReqPdu, subReqBuf)) return 1;
  sctp_send_data(client_fd, subReqBuf);
  printf("[qos-xapp] sent RICsubscriptionRequest (Style 2, macNodeId=%ld, %d bytes)\n", macNodeId, subReqBuf.len);

  // ---- 3. Receive RICsubscriptionResponse, confirm admission ----
  sctp_buffer_t subRespBuf{};
  if (sctp_receive_data(client_fd, subRespBuf) <= 0) {
    fprintf(stderr, "[qos-xapp] FAILED to receive RICsubscriptionResponse\n");
    return 1;
  }
  E2AP_PDU_t *subRespPdu = decode_pdu(subRespBuf);
  if (subRespPdu == nullptr) return 1;
  bool admitted = false;
  if (subRespPdu->present == E2AP_PDU_PR_successfulOutcome) {
    RICsubscriptionResponse_t &resp = subRespPdu->choice.successfulOutcome->value.choice.RICsubscriptionResponse;
    auto **ies = (RICsubscriptionResponse_IEs_t **)resp.protocolIEs.list.array;
    for (int i = 0; i < resp.protocolIEs.list.count; i++) {
      if (ies[i]->value.present == RICsubscriptionResponse_IEs__value_PR_RICaction_Admitted_List) {
        admitted = ies[i]->value.choice.RICaction_Admitted_List.list.count > 0;
      }
    }
  }
  printf("[qos-xapp] RICsubscriptionResponse: %s\n", admitted ? "ADMITTED" : "NOT ADMITTED (or Failure PDU)");
  ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, subRespPdu);
  if (!admitted) {
    fprintf(stderr, "[qos-xapp] subscription not admitted, exiting\n");
    return 1;
  }

  // ---- 4. Receive indications, decide, control ----
  int indicationCount = 0;
  int lastMaxPrbRatio = -1;
  while (indicationCount < maxIndications) {
    sctp_buffer_t buf{};
    int n = sctp_receive_data(client_fd, buf);
    if (n <= 0) {
      printf("[qos-xapp] connection closed by peer\n");
      break;
    }
    E2AP_PDU_t *pdu = decode_pdu(buf);
    if (pdu == nullptr) continue;

    int procCode = e2ap_asn1c_get_procedureCode(pdu);
    if (procCode == ProcedureCode_id_RICindication && pdu->present == E2AP_PDU_PR_initiatingMessage) {
      indicationCount++;
      RICindication_t &ind = pdu->choice.initiatingMessage->value.choice.RICindication;
      auto **ies = (RICindication_IEs_t **)ind.protocolIEs.list.array;
      const uint8_t *msgBuf = nullptr;
      long msgLen = 0;
      for (int i = 0; i < ind.protocolIEs.list.count; i++) {
        if (ies[i]->value.present == RICindication_IEs__value_PR_RICindicationMessage) {
          msgBuf = ies[i]->value.choice.RICindicationMessage.buf;
          msgLen = ies[i]->value.choice.RICindicationMessage.size;
        }
      }

      long dlDelay = 0, ulDelay = 0, dlPdr = 0, ulPdr = 0, qfi = 0;
      if (msgBuf != nullptr &&
          kpm_bridge_decode_style2_message(msgBuf, msgLen, &dlDelay, &ulDelay, &dlPdr, &ulPdr, &qfi)) {
        printf("[qos-xapp] indication #%d: dlDelay=%ldms ulDelay=%ldms dlPdr=%ldppm ulPdr=%ldppm qfi=%ld\n",
               indicationCount, dlDelay, ulDelay, dlPdr, ulPdr, qfi);

        int maxPrbRatio = decidePolicy(dlDelay, ulDelay, dlPdr, ulPdr);
        if (std::abs(maxPrbRatio - lastMaxPrbRatio) >= 5) {
          lastMaxPrbRatio = maxPrbRatio;
          sendControlRequest(client_fd, macNodeId, kRanFunctionIdRc, maxPrbRatio);
        }
      } else {
        fprintf(stderr, "[qos-xapp] indication #%d: FAILED to decode Style 2 message\n", indicationCount);
      }
    }
    else if (procCode == ProcedureCode_id_RICcontrol) {
      if (pdu->present == E2AP_PDU_PR_successfulOutcome) {
        printf("[qos-xapp] RICcontrolAcknowledge received -- policy applied\n");
      }
      else if (pdu->present == E2AP_PDU_PR_unsuccessfulOutcome) {
        printf("[qos-xapp] RICcontrolFailure received\n");
      }
    }

    ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, pdu);
  }

  printf("[qos-xapp] done: %d indications processed\n", indicationCount);
  return indicationCount > 0 ? 0 : 1;
}
