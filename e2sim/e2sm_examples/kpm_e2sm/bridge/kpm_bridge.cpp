/*
 * kpm_bridge.cpp
 *
 * Implementation of kpm_bridge.h. This is the ONLY place allowed to see
 * both kpm_e2sm's local E2SM-KPM ASN.1 types (via encode_kpm.hpp) and to
 * produce plain byte buffers for the rest of the world. Built into
 * libe2sim_kpm.so with hidden visibility (see CMakeLists.txt) so none of
 * the ASN.1 runtime symbols leak into the process-wide dynamic symbol
 * table, where they could collide with the same-named symbols exported by
 * libe2sim_shared.so (main e2sim, a different generation of the ASN.1
 * runtime, used for the unrelated E2AP types).
 */

#include "kpm_bridge.h"

extern "C" {
  #include "asn_application.h"
  #include "E2SM-KPM-IndicationMessage.h"
  #include "E2SM-KPM-IndicationHeader.h"
  #include "E2SM-KPM-RANfunction-Description.h"
}

#include "encode_kpm.hpp"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr size_t kScratchBufSize = 8192;

// Encodes an ASN.1 structure to a freshly-allocated buffer sized exactly to
// the encoded length and returns the encoded length (or -1 on failure,
// matching asn_enc_rval_t::encoded's contract).
//
// Deliberately does NOT ASN_STRUCT_FREE(structure) afterwards: this mirrors
// the original vendored v01.02 bridge's conservative default (its
// encode_kpm_* helpers embedded pointers to non-heap storage in some
// fields, so freeing segfaulted). The current v4.00 encoders no longer do
// that, but the small (order-100-byte) per-call leak is kept anyway rather
// than reintroducing a use-after-free risk for a marginal gain -- this is a
// research prototype, one call per KPM report, not a long-lived server.
template <typename T>
long encode_and_release(const asn_TYPE_descriptor_t *type_descriptor, T *structure, uint8_t **out_buf) {
  static thread_local uint8_t scratch[kScratchBufSize];

  asn_codec_ctx_t *opt_cod = nullptr;
  asn_enc_rval_t er = asn_encode_to_buffer(opt_cod, ATS_ALIGNED_BASIC_PER, type_descriptor,
                                            structure, scratch, kScratchBufSize);

  // Per asn_encode_to_buffer's contract, .encoded can exceed buffer_size
  // (snprintf-style) if the scratch buffer was too small to hold the whole
  // message -- in that case scratch was NOT fully written, so treat it as
  // a failure rather than reading past the end of scratch below.
  long encoded = (er.encoded > 0 && (size_t)er.encoded <= kScratchBufSize) ? er.encoded : -1;
  if (encoded > 0) {
    *out_buf = (uint8_t *)malloc(encoded);
    memcpy(*out_buf, scratch, encoded);
  }

  return encoded > 0 ? encoded : -1;
}

}  // namespace

long kpm_bridge_ran_function_description(uint8_t **out_buf) {
  auto *desc = (E2SM_KPM_RANfunction_Description_t *)calloc(1, sizeof(E2SM_KPM_RANfunction_Description_t));
  encode_kpm_function_description(desc);
  return encode_and_release(&asn_DEF_E2SM_KPM_RANfunction_Description, desc, out_buf);
}

long kpm_bridge_indication_header(const char *sender_name, uint8_t **out_buf) {
  auto *header = (E2SM_KPM_IndicationHeader_t *)calloc(1, sizeof(E2SM_KPM_IndicationHeader_t));
  encode_e2sm_kpm_indication_header(header, sender_name);
  return encode_and_release(&asn_DEF_E2SM_KPM_IndicationHeader, header, out_buf);
}

long kpm_bridge_style1_message(long dl_prb_usage, long ul_prb_usage, uint8_t **out_buf) {
  auto *msg = (E2SM_KPM_IndicationMessage_t *)calloc(1, sizeof(E2SM_KPM_IndicationMessage_t));
  encode_kpm_indication_message_generic(msg, {"RRU.PrbUsedDl", "RRU.PrbUsedUl"},
                                         {dl_prb_usage, ul_prb_usage}, 1000);
  return encode_and_release(&asn_DEF_E2SM_KPM_IndicationMessage, msg, out_buf);
}

namespace {
// Shared by kpm_bridge_style2_message and kpm_bridge_{encode,decode}_*
// below so the measurement-name list can't drift between what's encoded
// and what's decoded.
const std::vector<std::string> kStyle2MeasNames = {
    "SIMU5G.NonGbrDelayDl", "SIMU5G.NonGbrDelayUl", "SIMU5G.NonGbrPdrDl", "SIMU5G.NonGbrPdrUl", "SIMU5G.Qfi"};
}  // namespace

long kpm_bridge_style2_message(long dl_delay_ms, long ul_delay_ms, long dl_pdr_ppm, long ul_pdr_ppm, long qfi,
                                uint8_t **out_buf) {
  auto *msg = (E2SM_KPM_IndicationMessage_t *)calloc(1, sizeof(E2SM_KPM_IndicationMessage_t));
  encode_kpm_indication_message_generic(msg, kStyle2MeasNames, {dl_delay_ms, ul_delay_ms, dl_pdr_ppm, ul_pdr_ppm, qfi},
                                         1000);
  return encode_and_release(&asn_DEF_E2SM_KPM_IndicationMessage, msg, out_buf);
}

int kpm_bridge_decode_action_definition(const uint8_t *buf, long len, long *mac_node_id_out) {
  return decode_e2sm_kpm_action_definition(buf, (size_t)len, mac_node_id_out);
}

long kpm_bridge_encode_action_definition_style2(long mac_node_id, uint8_t **out_buf) {
  auto *actionDef = (E2SM_KPM_ActionDefinition_t *)calloc(1, sizeof(E2SM_KPM_ActionDefinition_t));
  encode_kpm_action_definition_style2(actionDef, mac_node_id, kStyle2MeasNames, 1000);
  return encode_and_release(&asn_DEF_E2SM_KPM_ActionDefinition, actionDef, out_buf);
}

int kpm_bridge_decode_style2_message(const uint8_t *buf, long len, long *dl_delay_ms_out, long *ul_delay_ms_out,
                                      long *dl_pdr_ppm_out, long *ul_pdr_ppm_out, long *qfi_out) {
  std::vector<long> values;
  if (!decode_kpm_indication_message_generic(buf, (size_t)len, kStyle2MeasNames, &values))
    return 0;
  *dl_delay_ms_out = values[0];
  *ul_delay_ms_out = values[1];
  *dl_pdr_ppm_out = values[2];
  *ul_pdr_ppm_out = values[3];
  *qfi_out = values[4];
  return 1;
}

namespace {
// Same order as enum kpm_bridge_drb_col.
const std::vector<std::string> kCellDrbMeasNames = {
    "SIMU5G.Drb.TimeMs", "SIMU5G.Drb.Ue", "SIMU5G.Drb.Id", "SIMU5G.Drb.Gbr", "SIMU5G.Drb.PdbMs",
    "SIMU5G.Drb.Priority", "SIMU5G.Drb.DelayDlUs", "SIMU5G.Drb.BufferDl", "SIMU5G.Drb.VolumeDl",
    "SIMU5G.Drb.PrbDl", "SIMU5G.Drb.BytesPerPrbDlMilli", "SIMU5G.Drb.CellPrbDl"};
}  // namespace

long kpm_bridge_cell_drb_message(const long long *values, int n_rows, long period_ms, uint8_t **out_buf) {
  if (n_rows <= 0 || kCellDrbMeasNames.size() != KPM_DRB_COLS) return -1;
  auto *msg = (E2SM_KPM_IndicationMessage_t *)calloc(1, sizeof(E2SM_KPM_IndicationMessage_t));
  encode_kpm_indication_message_table(msg, kCellDrbMeasNames, values, n_rows, period_ms);
  long len = encode_and_release(&asn_DEF_E2SM_KPM_IndicationMessage, msg, out_buf);
  ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_IndicationMessage, msg);
  return len;
}

int kpm_bridge_decode_cell_drb_message(const uint8_t *buf, long len, long long *values_out, int max_rows) {
  return decode_kpm_indication_message_table(buf, (size_t)len, kCellDrbMeasNames, values_out, max_rows);
}

long kpm_bridge_encode_action_definition_cell_drb(long period_ms, uint8_t **out_buf) {
  auto *actionDef = (E2SM_KPM_ActionDefinition_t *)calloc(1, sizeof(E2SM_KPM_ActionDefinition_t));
  encode_kpm_action_definition_format1(actionDef, KPM_BRIDGE_STYLE_CELL_DRB, kCellDrbMeasNames, period_ms);
  long len = encode_and_release(&asn_DEF_E2SM_KPM_ActionDefinition, actionDef, out_buf);
  ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_ActionDefinition, actionDef);
  return len;
}

void kpm_bridge_free(uint8_t *buf) { free(buf); }
