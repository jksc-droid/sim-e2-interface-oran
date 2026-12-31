// Standalone "fake RIC" for live end-to-end validation of a real RIC
// CONTROL REQUEST against the actual E2AgentApp running inside a live
// OMNeT++ simulation -- no docker, no oran-sc-ric, no Python/asn1tools.
//
// Why this exists: the E2 Node (E2AgentApp, via e2sim's SCTP layer) is
// always the SCTP CLIENT -- it dials out to the RIC
// (E2Sim::connect_and_setup/run_loop both call sctp_start_client). To
// receive that connection and send it a control request, this program has
// to play the RIC's role: SCTP SERVER. It reuses e2sim's own
// sctp_start_server/sctp_accept_connection (src/SCTP/e2sim_sctp.*) --
// exactly the primitives E2AgentApp's own library already links -- so no
// new networking code, only orchestration.
//
// generate_e2apv1_setup_response() (already in encode_e2apv1.cpp, unused by
// anything else) builds a minimal E2setupResponse (GlobalRIC-ID only, no
// TransactionID/RANfunctionsAccepted/E2nodeComponentConfigAdditionAck even
// though those are PRESENCE mandatory per the ASN.1 module comment). This
// is fine here: e2ap_message_handler.cpp's e2ap_handle_sctp_data only logs
// "Received SETUP-RESPONSE-SUCCESS" on receipt (confirmed by reading it --
// no field is validated), and E2AgentApp.cc has no setup-response handling
// of its own at all. A spec-complete response is not required to unblock
// the E2 Node.
//
// After Setup, sends one real RICcontrolRequest (E2SM-RC Style 2/Action 6,
// built via rc_bridge_encode_control_request_style2 +
// generate_e2apv1_control_request_parameterized -- both already validated
// offline in test_control_request_e2ap_roundtrip.cpp) and waits for the
// RICcontrolAcknowledge/Failure response, decoding and printing it.

// <vector> must be included before rc_bridge.h/e2sim_sctp.hpp: they
// transitively pull in e2sim_defs.h, whose `#define min(a, b) ...` macro
// corrupts std::copy/std::min declarations inside STL headers if parsed
// after the macro is defined (same issue already worked around in
// e2ap_message_handler.cpp with <stdexcept>).
#include <vector>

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
#include "Cause.h"
}

#include <e2sim_sctp.hpp>
#include <encode_e2apv1.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

bool encode_pdu(E2AP_PDU_t *pdu, sctp_buffer_t &out) {
  asn_enc_rval_t er =
      asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu, out.buffer, sizeof(out.buffer));
  if (er.encoded < 0) {
    fprintf(stderr, "[fake-ric] FAILED to encode E2AP PDU\n");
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
    fprintf(stderr, "[fake-ric] FAILED to decode incoming E2AP PDU (code=%d, consumed=%zu)\n", dr.code, dr.consumed);
    ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, pdu);
    return nullptr;
  }
  return pdu;
}

}  // namespace

int main(int argc, char **argv) {
  const char *ricIp = argc > 1 ? argv[1] : "127.0.0.1";
  const int ricPort = argc > 2 ? atoi(argv[2]) : 36421;
  const long macNodeId = argc > 3 ? atol(argv[3]) : 2049;
  const int minRatio = argc > 4 ? atoi(argv[4]) : 10;
  const int maxRatio = argc > 5 ? atoi(argv[5]) : 30;
  const int dedicatedRatio = argc > 6 ? atoi(argv[6]) : 100;
  const long ranFunctionIdRc = 3;  // E2AgentApp::ranFunctionIdRc_ (E2AgentApp.h)

  printf("[fake-ric] listening on %s:%d (macNodeId=%ld, min=%d, max=%d, dedicated=%d)\n", ricIp, ricPort, macNodeId,
         minRatio, maxRatio, dedicatedRatio);

  int server_fd = sctp_start_server(ricIp, ricPort);
  if (server_fd < 0) {
    fprintf(stderr, "[fake-ric] FAILED to start SCTP server\n");
    return 1;
  }

  printf("[fake-ric] waiting for E2 Node to connect...\n");
  int client_fd = sctp_accept_connection(ricIp, server_fd);
  if (client_fd < 0) {
    fprintf(stderr, "[fake-ric] FAILED to accept connection\n");
    return 1;
  }
  printf("[fake-ric] E2 Node connected (fd=%d)\n", client_fd);

  // ---- 1. Receive E2setupRequest, reply with E2setupResponse ----
  sctp_buffer_t setupReqBuf{};
  if (sctp_receive_data(client_fd, setupReqBuf) <= 0) {
    fprintf(stderr, "[fake-ric] FAILED to receive E2setupRequest\n");
    return 1;
  }
  E2AP_PDU_t *setupReqPdu = decode_pdu(setupReqBuf);
  if (setupReqPdu == nullptr) return 1;
  int setupProcCode = e2ap_asn1c_get_procedureCode(setupReqPdu);
  printf("[fake-ric] received PDU: procedureCode=%d, present=%d (want E2setup=%ld, initiatingMessage=%d)\n",
         setupProcCode, setupReqPdu->present, ProcedureCode_id_E2setup, E2AP_PDU_PR_initiatingMessage);
  ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, setupReqPdu);

  auto *setupRespPdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  encoding::generate_e2apv1_setup_response(setupRespPdu);
  sctp_buffer_t setupRespBuf{};
  if (!encode_pdu(setupRespPdu, setupRespBuf)) return 1;
  sctp_send_data(client_fd, setupRespBuf);
  printf("[fake-ric] sent E2setupResponse (%d bytes)\n", setupRespBuf.len);

  // ---- 2. Build and send a real RIC CONTROL REQUEST (Style 2/Action 6) ----
  uint8_t *headerBuf = nullptr, *messageBuf = nullptr;
  long headerLen = 0, messageLen = 0;
  if (!rc_bridge_encode_control_request_style2(macNodeId, minRatio, maxRatio, dedicatedRatio, &headerBuf, &headerLen,
                                                &messageBuf, &messageLen)) {
    fprintf(stderr, "[fake-ric] FAILED to encode E2SM-RC control payload\n");
    return 1;
  }

  auto *ctrlReqPdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  encoding::generate_e2apv1_control_request_parameterized(ctrlReqPdu, /*reqRequestorId=*/1001, /*reqInstanceId=*/1,
                                                            ranFunctionIdRc, headerBuf, (int)headerLen, messageBuf,
                                                            (int)messageLen, /*has_ack_request=*/false,
                                                            /*ack_request=*/0);
  sctp_buffer_t ctrlReqBuf{};
  if (!encode_pdu(ctrlReqPdu, ctrlReqBuf)) return 1;
  sctp_send_data(client_fd, ctrlReqBuf);
  printf("[fake-ric] sent RICcontrolRequest (%d bytes)\n", ctrlReqBuf.len);

  // ---- 3. Receive and decode the response ----
  sctp_buffer_t ctrlRespBuf{};
  if (sctp_receive_data(client_fd, ctrlRespBuf) <= 0) {
    fprintf(stderr, "[fake-ric] FAILED to receive control response\n");
    return 1;
  }
  E2AP_PDU_t *ctrlRespPdu = decode_pdu(ctrlRespBuf);
  if (ctrlRespPdu == nullptr) return 1;

  int respProcCode = e2ap_asn1c_get_procedureCode(ctrlRespPdu);
  printf("[fake-ric] received response: procedureCode=%d (want RICcontrol=%ld), present=%d\n", respProcCode,
         ProcedureCode_id_RICcontrol, ctrlRespPdu->present);

  bool pass = false;
  if (ctrlRespPdu->present == E2AP_PDU_PR_successfulOutcome) {
    RICcontrolAcknowledge_t &ack = ctrlRespPdu->choice.successfulOutcome->value.choice.RICcontrolAcknowledge;
    printf("[fake-ric] RICcontrolAcknowledge received (%d IEs) -- E2 Node ACCEPTED and applied the policy\n",
           ack.protocolIEs.list.count);
    pass = true;
  } else if (ctrlRespPdu->present == E2AP_PDU_PR_unsuccessfulOutcome) {
    RICcontrolFailure_t &fail = ctrlRespPdu->choice.unsuccessfulOutcome->value.choice.RICcontrolFailure;
    printf("[fake-ric] RICcontrolFailure received (%d IEs) -- E2 Node REJECTED the request\n",
           fail.protocolIEs.list.count);
  } else {
    fprintf(stderr, "[fake-ric] unexpected PDU shape in response\n");
  }
  ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, ctrlRespPdu);

  printf("[fake-ric] %s\n", pass ? "PASS" : "FAIL");
  return pass ? 0 : 1;
}
