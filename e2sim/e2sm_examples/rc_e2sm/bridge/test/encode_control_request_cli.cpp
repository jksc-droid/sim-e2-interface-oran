// Standalone CLI: encodes a spec-correct E2AP RICcontrolRequest PDU and
// prints it as hex on stdout. Not a test harness -- a production utility,
// meant to be shelled out to from third-party Python xApp code
// (test_ric/oran-sc-ric/xApps/python/lib/e2sm_rc_module.py's
// _build_ric_control_request) that cannot produce correct Aligned PER
// bytes for this message itself (see Simu5G/doc/fixes -- both the
// hand-rolled byte scheme that function used, and the asn1tools route,
// were investigated and ruled out).
//
// Usage: encode_control_request_cli <reqRequestorId> <reqInstanceId>
//        <ranFunctionId> <ackRequest 0|1|-1> <header_hex> <message_hex>
// ackRequest=-1 omits the optional RICcontrolAckRequest IE entirely.
// Prints the encoded PDU as lowercase hex (no separators) on stdout, or
// exits non-zero with an error on stderr on failure.

#include <encode_e2apv1.hpp>

extern "C" {
#include "asn_application.h"
#include "E2AP-PDU.h"
}

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> hexToBytes(const std::string &hex) {
  std::vector<uint8_t> out;
  out.reserve(hex.size() / 2);
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back((uint8_t)strtoul(hex.substr(i, 2).c_str(), nullptr, 16));
  }
  return out;
}

}  // namespace

int main(int argc, char **argv) {
  if (argc != 7) {
    fprintf(stderr,
            "usage: %s <reqRequestorId> <reqInstanceId> <ranFunctionId> <ackRequest 0|1|-1> "
            "<header_hex> <message_hex>\n",
            argv[0]);
    return 1;
  }

  long reqRequestorId = atol(argv[1]);
  long reqInstanceId = atol(argv[2]);
  long ranFunctionId = atol(argv[3]);
  int ackRequestArg = atoi(argv[4]);
  std::vector<uint8_t> header = hexToBytes(argv[5]);
  std::vector<uint8_t> message = hexToBytes(argv[6]);

  if (header.empty() || message.empty()) {
    fprintf(stderr, "error: header_hex/message_hex decoded to zero bytes\n");
    return 1;
  }

  auto *pdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
  bool hasAck = ackRequestArg >= 0;
  encoding::generate_e2apv1_control_request_parameterized(pdu, reqRequestorId, reqInstanceId, ranFunctionId,
                                                            header.data(), (int)header.size(), message.data(),
                                                            (int)message.size(), hasAck, hasAck ? ackRequestArg : 0);

  uint8_t outBuf[4096];
  asn_enc_rval_t er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu, outBuf, sizeof(outBuf));
  if (er.encoded < 0) {
    fprintf(stderr, "error: failed to encode RICcontrolRequest\n");
    return 1;
  }

  for (long i = 0; i < er.encoded; i++) printf("%02x", outBuf[i]);
  printf("\n");
  return 0;
}
