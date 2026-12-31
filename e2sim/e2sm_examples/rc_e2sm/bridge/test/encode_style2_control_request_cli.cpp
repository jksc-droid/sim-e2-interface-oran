// Standalone CLI: encodes a complete, spec-correct E2AP RICcontrolRequest
// for E2SM-RC Style 2/Action 6 (RRM Policy Ratio, per-UE PRB quota) and
// prints it as hex on stdout. Production utility, not a test harness --
// meant to be shelled out to from third-party Python xApp code
// (test_ric/oran-sc-ric/xApps/python/lib/e2sm_rc_module.py's
// send_control_request_style_2_action_6), which cannot produce correct
// Aligned PER bytes for either the E2AP envelope (see
// encode_control_request_cli.cpp) OR, discovered 2026-08-31, the E2SM-RC
// payload itself: e2sm_rc_packer.py's asn1tools-based
// pack_ric_control_header_f1/pack_ric_control_msg produce bytes that fail
// to decode (header) or decode into unrelated garbage (message) when
// checked directly against the real E2SM-RC ASN.1 grammar -- a previous
// session's assumption that this side already worked via asn1tools was
// never actually verified end-to-end. This tool bypasses both the E2AP and
// E2SM-RC encoding on the Python side entirely, reusing
// rc_bridge_encode_control_request_style2 (already validated live,
// Simu5G/doc/fixes/2026-08-31-e2-ric-control-request-encoder.md) for the
// whole PDU in one shot.
//
// Usage: encode_style2_control_request_cli <reqRequestorId> <reqInstanceId>
//        <ranFunctionId> <macNodeId> <minPrbRatio> <maxPrbRatio>
//        <dedicatedPrbRatio> <ackRequest 0|1|-1>
// ackRequest=-1 omits the optional RICcontrolAckRequest IE entirely.
// Prints the encoded PDU as lowercase hex (no separators) on stdout, or
// exits non-zero with an error on stderr on failure.

#include "rc_bridge.h"

#include <encode_e2apv1.hpp>

extern "C" {
#include "asn_application.h"
#include "E2AP-PDU.h"
}

#include <cstdint>
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
  if (argc != 9) {
    fprintf(stderr,
            "usage: %s <reqRequestorId> <reqInstanceId> <ranFunctionId> <macNodeId> "
            "<minPrbRatio> <maxPrbRatio> <dedicatedPrbRatio> <ackRequest 0|1|-1>\n",
            argv[0]);
    return 1;
  }

  long reqRequestorId = atol(argv[1]);
  long reqInstanceId = atol(argv[2]);
  long ranFunctionId = atol(argv[3]);
  long macNodeId = atol(argv[4]);
  int minPrbRatio = atoi(argv[5]);
  int maxPrbRatio = atoi(argv[6]);
  int dedicatedPrbRatio = atoi(argv[7]);
  int ackRequestArg = atoi(argv[8]);

  uint8_t *headerBuf = nullptr, *messageBuf = nullptr;
  long headerLen = 0, messageLen = 0;
  if (!rc_bridge_encode_control_request_style2(macNodeId, minPrbRatio, maxPrbRatio, dedicatedPrbRatio, &headerBuf,
                                                &headerLen, &messageBuf, &messageLen)) {
    fprintf(stderr, "error: failed to encode E2SM-RC Style 2/Action 6 payload\n");
    return 1;
  }

  auto *pdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  bool hasAck = ackRequestArg >= 0;
  encoding::generate_e2apv1_control_request_parameterized(pdu, reqRequestorId, reqInstanceId, ranFunctionId,
                                                            headerBuf, (int)headerLen, messageBuf, (int)messageLen,
                                                            hasAck, hasAck ? ackRequestArg : 0);

  uint8_t outBuf[4096];
  asn_enc_rval_t er =
      asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu, outBuf, sizeof(outBuf));
  if (er.encoded < 0) {
    fprintf(stderr, "error: failed to encode RICcontrolRequest\n");
    return 1;
  }

  for (long i = 0; i < er.encoded; i++) printf("%02x", outBuf[i]);
  printf("\n");
  return 0;
}
