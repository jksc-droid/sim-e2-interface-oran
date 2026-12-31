// Filter used by the rrm_dl_xapp.py xApp: encodes per-DRB RICcontrolRequests (SIMU5G extension of E2SM-RC
// Style 2 / Action 6, see rc_bridge_encode_control_request_drb). Same role as
// encode_style2_control_request_cli.cpp, but one long-lived process instead of one process per message.
// stdin:  "<requestorId> <instanceId> <ranFunctionId> <macNodeId> <drb> <min> <max> <dedicated>" per line
// stdout: the complete E2AP PDU in hex, one line per input line ("ERR ..." if it cannot be encoded)
#include "rc_bridge.h"

#include <encode_e2apv1.hpp>

extern "C" {
#include "asn_application.h"
#include "E2AP-PDU.h"
}

#include <cstdio>
#include <cstdlib>

int main() {
  char line[256];
  while (fgets(line, sizeof(line), stdin)) {
    long req, inst, func, ue;
    int drb, mn, mx, dd;
    uint8_t *h = nullptr, *m = nullptr;
    long hl = 0, ml = 0;
    if (sscanf(line, "%ld %ld %ld %ld %d %d %d %d", &req, &inst, &func, &ue, &drb, &mn, &mx, &dd) != 8 ||
        !rc_bridge_encode_control_request_drb(ue, drb, mn, mx, dd, &h, &hl, &m, &ml)) {
      printf("ERR bad input or E2SM-RC encoding failure\n");
      fflush(stdout);
      continue;
    }
    auto *pdu = (E2AP_PDU_t *)calloc(1, sizeof(E2AP_PDU_t));
    encoding::generate_e2apv1_control_request_parameterized(pdu, req, inst, func, h, (int)hl, m, (int)ml, true, 1);
    uint8_t out[4096];
    asn_enc_rval_t er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu, out, sizeof(out));
    if (er.encoded <= 0 || er.encoded > (long)sizeof(out))
      printf("ERR E2AP encoding failure");
    else
      for (long i = 0; i < er.encoded; i++) printf("%02x", out[i]);
    printf("\n");
    fflush(stdout);
    ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, pdu);
    free(h);
    free(m);
  }
  return 0;
}
