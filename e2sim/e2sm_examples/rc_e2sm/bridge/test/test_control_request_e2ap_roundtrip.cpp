// Full end-to-end offline validation of a real RIC CONTROL REQUEST: builds
// the E2SM-RC Style 2/Action 6 payload via rc_bridge_encode_control_request_
// style2 (rc_e2sm's own ASN.1 tree, isolated behind rc_bridge.h's
// primitive-only API), wraps it in a real E2AP RICcontrolRequest envelope
// via encoding::generate_e2apv1_control_request_parameterized (e2sim's own,
// separate E2AP ASN.1 tree), encodes the whole PDU to Aligned PER bytes,
// decodes those bytes back with the SAME asn_decode() call
// e2ap_message_handler.cpp uses on receipt, and feeds the extracted
// header/message octet strings back through rc_bridge_decode_control_request
// to confirm the full pipeline (E2AP + E2SM-RC) round-trips correctly.
//
// Why this exists: closes the Phase 4 gap -- the only ready-made live
// sender (test_ric/oran-sc-ric/xApps/python/simple_rc_xapp.py) hand-rolls
// its E2AP envelope byte-by-byte and produces invalid Aligned PER (see
// ../README.md). This proves a spec-correct RICcontrolRequest CAN be built
// end-to-end with tools already in this codebase, entirely offline (no
// SCTP, no live RIC) -- the two ASN.1 trees (e2sim's own E2AP tree, and
// rc_e2sm's separate E2SM-RC tree) only ever meet through this file, at
// the primitive (uint8_t*/long/int) boundary, same rule rc_bridge.h itself
// documents.

#include "rc_bridge.h"

extern "C" {
#include "asn_application.h"
#include "E2AP-PDU.h"
#include "InitiatingMessage.h"
#include "ProtocolIE-Field.h"
#include "RICcontrolRequest.h"
}

#include <encode_e2apv1.hpp>

#include <cstdio>
#include <cstdlib>

int main() {
  const long kMacNodeId = 2049;
  const long kMin = 10, kMax = 30, kDedicated = 100;
  const long kRanFunctionId = 3;
  const long kReqRequestorId = 1001;
  const long kReqInstanceId = 1;

  // ---- 1. E2SM-RC payload (rc_bridge, isolated ASN.1 tree) ----
  uint8_t *headerBuf = nullptr, *messageBuf = nullptr;
  long headerLen = 0, messageLen = 0;
  int encOk = rc_bridge_encode_control_request_style2(kMacNodeId, kMin, kMax, kDedicated, &headerBuf, &headerLen,
                                                        &messageBuf, &messageLen);
  printf("[test] rc_bridge_encode_control_request_style2 returned %d (header=%ld bytes, message=%ld bytes)\n",
         encOk, headerLen, messageLen);
  if (!encOk) {
    fprintf(stderr, "[test] FAILED to encode E2SM-RC payload\n");
    return 1;
  }

  // ---- 2. Wrap in a real E2AP RICcontrolRequest (e2sim's own ASN.1 tree) ----
  auto *pdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  encoding::generate_e2apv1_control_request_parameterized(pdu, kReqRequestorId, kReqInstanceId, kRanFunctionId,
                                                            headerBuf, (int)headerLen, messageBuf, (int)messageLen,
                                                            /*has_ack_request=*/false, /*ack_request=*/0);

  uint8_t e2apBuf[4096];
  asn_enc_rval_t er =
      asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu, e2apBuf, sizeof(e2apBuf));
  printf("[test] E2AP RICcontrolRequest encoded: %ld bytes\n", (long)er.encoded);
  if (er.encoded < 0) {
    fprintf(stderr, "[test] FAILED to encode E2AP envelope\n");
    return 1;
  }

  // ---- 3. Decode back exactly like e2ap_message_handler.cpp does on receipt ----
  E2AP_PDU_t *decoded = nullptr;
  asn_dec_rval_t dr =
      asn_decode(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, (void **)&decoded, e2apBuf, (size_t)er.encoded);
  printf("[test] E2AP decode rval.code=%d, consumed=%zu\n", dr.code, dr.consumed);
  if (dr.code != RC_OK || decoded == nullptr) {
    fprintf(stderr, "[test] FAILED to decode E2AP envelope\n");
    return 1;
  }

  long decodedFuncId = encoding::get_function_id_from_control_request(decoded);
  printf("[test] decoded RANfunctionID=%ld (want %ld)\n", decodedFuncId, kRanFunctionId);

  // ---- 4. Extract header/message octet strings from the decoded PDU ----
  RICcontrolRequest_t req = decoded->choice.initiatingMessage->value.choice.RICcontrolRequest;
  auto **ies = (RICcontrolRequest_IEs_t **)req.protocolIEs.list.array;
  const uint8_t *decHeaderBuf = nullptr, *decMessageBuf = nullptr;
  long decHeaderLen = 0, decMessageLen = 0;
  for (int i = 0; i < req.protocolIEs.list.count; i++) {
    RICcontrolRequest_IEs_t *ie = ies[i];
    if (ie->value.present == RICcontrolRequest_IEs__value_PR_RICcontrolHeader) {
      decHeaderBuf = ie->value.choice.RICcontrolHeader.buf;
      decHeaderLen = ie->value.choice.RICcontrolHeader.size;
    } else if (ie->value.present == RICcontrolRequest_IEs__value_PR_RICcontrolMessage) {
      decMessageBuf = ie->value.choice.RICcontrolMessage.buf;
      decMessageLen = ie->value.choice.RICcontrolMessage.size;
    }
  }
  if (decHeaderBuf == nullptr || decMessageBuf == nullptr) {
    fprintf(stderr, "[test] FAILED: decoded PDU missing header/message IE\n");
    return 1;
  }

  // ---- 5. Feed back through rc_bridge_decode_control_request ----
  long outMacNodeId = 0;
  int outMin = 0, outMax = 0, outDedicated = 0;
  int decOk = rc_bridge_decode_control_request(decHeaderBuf, decHeaderLen, decMessageBuf, decMessageLen,
                                                &outMacNodeId, &outMin, &outMax, &outDedicated);
  printf("[test] rc_bridge_decode_control_request returned %d\n", decOk);
  printf("[test] macNodeId=%ld (want %ld), min=%d (want %ld), max=%d (want %ld), dedicated=%d (want %ld)\n",
         outMacNodeId, kMacNodeId, outMin, kMin, outMax, kMax, outDedicated, kDedicated);

  bool pass = decOk == 1 && decodedFuncId == kRanFunctionId && outMacNodeId == kMacNodeId && outMin == kMin &&
              outMax == kMax && outDedicated == kDedicated;
  printf("[test] %s\n", pass ? "PASS" : "FAIL");
  return pass ? 0 : 1;
}
