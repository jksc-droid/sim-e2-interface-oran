/*
 * rc_bridge.cpp
 *
 * Implementation of rc_bridge.h. The ONLY place allowed to see both
 * rc_e2sm's local E2SM-RC ASN.1 types and to produce/consume plain byte
 * buffers for the rest of the world. Built into libe2sim_rc.so with hidden
 * visibility (see CMakeLists.txt), same rationale as kpm_bridge.cpp.
 */

#include "rc_bridge.h"

extern "C" {
  #include "asn_application.h"
  #include "E2SM-RC-RANFunctionDefinition.h"
  #include "E2SM-RC-ControlHeader.h"
  #include "E2SM-RC-ControlMessage.h"
  #include "RANParameter-STRUCTURE.h"
  #include "RANParameter-LIST.h"
}

#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <utility>

namespace {

constexpr size_t kScratchBufSize = 8192;

void set_printable_string(PrintableString_t *dst, const char *str) {
  OCTET_STRING_fromString(dst, str);
}

template <typename T>
long encode_and_release(const asn_TYPE_descriptor_t *type_descriptor, T *structure, uint8_t **out_buf) {
  static thread_local uint8_t scratch[kScratchBufSize];

  asn_enc_rval_t er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, type_descriptor,
                                            structure, scratch, kScratchBufSize);

  long encoded = (er.encoded > 0 && (size_t)er.encoded <= kScratchBufSize) ? er.encoded : -1;
  if (encoded > 0) {
    *out_buf = (uint8_t *)malloc(encoded);
    memcpy(*out_buf, scratch, encoded);
  }
  return encoded > 0 ? encoded : -1;
}

// ElementTrue and ElementFalse are structurally identical (both just wrap
// an optional RANParameter-Value) -- the ASN.1 CHOICE arm name is not a
// boolean flag on the value itself, and the reference xApp's packer
// (e2sm_rc_module.py::send_control_request_style_2_action_6) happens to
// use ElementFalse for every scalar leaf in this message, so both arms
// must be accepted.
bool extractValueInt(RANParameter_ValueType_t *vt, long *out) {
  RANParameter_Value_t *val = nullptr;
  if (vt->present == RANParameter_ValueType_PR_ranP_Choice_ElementTrue) {
    auto *elem = vt->choice.ranP_Choice_ElementTrue;
    if (elem != nullptr) val = elem->ranParameter_value;
  } else if (vt->present == RANParameter_ValueType_PR_ranP_Choice_ElementFalse) {
    auto *elem = vt->choice.ranP_Choice_ElementFalse;
    if (elem != nullptr) val = elem->ranParameter_value;
  }
  if (val != nullptr && val->present == RANParameter_Value_PR_valueInt) {
    *out = val->choice.valueInt;
    return true;
  }
  return false;
}

// Recursively searches a RANParameter-STRUCTURE (Structure/List nodes only
// -- ElementTrue/ElementFalse are leaves) for the first item whose
// ranParameter_ID == wantId, returning its scalar valueInt.
bool findValueInt(RANParameter_STRUCTURE_t *st, long wantId, long *out) {
  if (st == nullptr || st->sequence_of_ranParameters == nullptr) return false;

  auto &list = st->sequence_of_ranParameters->list;
  for (int i = 0; i < list.count; i++) {
    RANParameter_STRUCTURE_Item_t *item = list.array[i];
    if (item == nullptr || item->ranParameter_valueType == nullptr) continue;

    if ((long)item->ranParameter_ID == wantId) {
      if (extractValueInt(item->ranParameter_valueType, out)) return true;
      continue;
    }

    if (item->ranParameter_valueType->present == RANParameter_ValueType_PR_ranP_Choice_Structure) {
      auto *nested = item->ranParameter_valueType->choice.ranP_Choice_Structure;
      if (nested != nullptr && findValueInt(nested->ranParameter_Structure, wantId, out)) return true;
    } else if (item->ranParameter_valueType->present == RANParameter_ValueType_PR_ranP_Choice_List) {
      auto *listNode = item->ranParameter_valueType->choice.ranP_Choice_List;
      if (listNode != nullptr && listNode->ranParameter_List != nullptr) {
        auto &sublist = listNode->ranParameter_List->list_of_ranParameter.list;
        for (int j = 0; j < sublist.count; j++) {
          if (findValueInt(sublist.array[j], wantId, out)) return true;
        }
      }
    }
  }
  return false;
}

// ---- Style 2 / Action 6 encode helpers (mirror test_rc_roundtrip.cpp) ----

RANParameter_ValueType_t *wrapElementFalseInt(long value) {
  auto *vt = (RANParameter_ValueType_t *)calloc(1, sizeof(RANParameter_ValueType_t));
  vt->present = RANParameter_ValueType_PR_ranP_Choice_ElementFalse;
  auto *elem = (RANParameter_ValueType_Choice_ElementFalse_t *)calloc(
      1, sizeof(RANParameter_ValueType_Choice_ElementFalse_t));
  elem->ranParameter_value = (RANParameter_Value_t *)calloc(1, sizeof(RANParameter_Value_t));
  elem->ranParameter_value->present = RANParameter_Value_PR_valueInt;
  elem->ranParameter_value->choice.valueInt = value;
  vt->choice.ranP_Choice_ElementFalse = elem;
  return vt;
}

RANParameter_ValueType_t *wrapElementFalseOctS(const uint8_t *buf, size_t len) {
  auto *vt = (RANParameter_ValueType_t *)calloc(1, sizeof(RANParameter_ValueType_t));
  vt->present = RANParameter_ValueType_PR_ranP_Choice_ElementFalse;
  auto *elem = (RANParameter_ValueType_Choice_ElementFalse_t *)calloc(
      1, sizeof(RANParameter_ValueType_Choice_ElementFalse_t));
  elem->ranParameter_value = (RANParameter_Value_t *)calloc(1, sizeof(RANParameter_Value_t));
  elem->ranParameter_value->present = RANParameter_Value_PR_valueOctS;
  OCTET_STRING_fromBuf(&elem->ranParameter_value->choice.valueOctS, (const char *)buf, (int)len);
  vt->choice.ranP_Choice_ElementFalse = elem;
  return vt;
}

RANParameter_ValueType_t *wrapStructure(RANParameter_STRUCTURE_t *st) {
  auto *vt = (RANParameter_ValueType_t *)calloc(1, sizeof(RANParameter_ValueType_t));
  vt->present = RANParameter_ValueType_PR_ranP_Choice_Structure;
  auto *wrap = (RANParameter_ValueType_Choice_Structure_t *)calloc(
      1, sizeof(RANParameter_ValueType_Choice_Structure_t));
  wrap->ranParameter_Structure = st;
  vt->choice.ranP_Choice_Structure = wrap;
  return vt;
}

RANParameter_ValueType_t *wrapList(RANParameter_LIST_t *l) {
  auto *vt = (RANParameter_ValueType_t *)calloc(1, sizeof(RANParameter_ValueType_t));
  vt->present = RANParameter_ValueType_PR_ranP_Choice_List;
  auto *wrap = (RANParameter_ValueType_Choice_List_t *)calloc(1, sizeof(RANParameter_ValueType_Choice_List_t));
  wrap->ranParameter_List = l;
  vt->choice.ranP_Choice_List = wrap;
  return vt;
}

RANParameter_STRUCTURE_Item_t *rp_item(long id, RANParameter_ValueType_t *vt) {
  auto *it = (RANParameter_STRUCTURE_Item_t *)calloc(1, sizeof(RANParameter_STRUCTURE_Item_t));
  it->ranParameter_ID = id;
  it->ranParameter_valueType = vt;
  return it;
}

RANParameter_STRUCTURE_t *rp_structure(std::initializer_list<RANParameter_STRUCTURE_Item_t *> items) {
  auto *st = (RANParameter_STRUCTURE_t *)calloc(1, sizeof(RANParameter_STRUCTURE_t));
  st->sequence_of_ranParameters =
      (decltype(st->sequence_of_ranParameters))calloc(1, sizeof(*st->sequence_of_ranParameters));
  for (auto *it : items) ASN_SEQUENCE_ADD(&st->sequence_of_ranParameters->list, it);
  return st;
}

RANParameter_LIST_t *rp_list(std::initializer_list<RANParameter_STRUCTURE_t *> structs) {
  auto *l = (RANParameter_LIST_t *)calloc(1, sizeof(RANParameter_LIST_t));
  for (auto *s : structs) ASN_SEQUENCE_ADD(&l->list_of_ranParameter.list, s);
  return l;
}

// Encodes header + message with the given integer leaves (RANParameter-ID, value) in the RRM-Policy node.
int encode_rrm_policy(long mac_node_id, std::initializer_list<std::pair<long, long>> leaves,
                      uint8_t **header_buf_out, long *header_len_out,
                      uint8_t **message_buf_out, long *message_len_out) {
  // ---- ControlHeader-Format1 ----
  auto *header = (E2SM_RC_ControlHeader_t *)calloc(1, sizeof(E2SM_RC_ControlHeader_t));
  header->ric_controlHeader_formats.present =
      E2SM_RC_ControlHeader__ric_controlHeader_formats_PR_controlHeader_Format1;
  auto &hfmt1 = header->ric_controlHeader_formats.choice.controlHeader_Format1;
  hfmt1.ueID = (UEID_t *)calloc(1, sizeof(UEID_t));
  hfmt1.ueID->present = UEID_PR_gNB_DU_UEID;
  hfmt1.ueID->choice.gNB_DU_UEID = (UEID_GNB_DU_t *)calloc(1, sizeof(UEID_GNB_DU_t));
  hfmt1.ueID->choice.gNB_DU_UEID->gNB_CU_UE_F1AP_ID = (GNB_CU_UE_F1AP_ID_t)mac_node_id;
  hfmt1.ric_Style_Type = 2;
  hfmt1.ric_ControlAction_ID = 6;

  long headerLen = encode_and_release(&asn_DEF_E2SM_RC_ControlHeader, header, header_buf_out);
  ASN_STRUCT_FREE(asn_DEF_E2SM_RC_ControlHeader, header);
  if (headerLen < 0) return 0;

  // ---- ControlMessage-Format1 ---- (PLMN "00101" BCD, same as
  // test_rc_roundtrip.cpp; content is irrelevant to the decoder, included
  // for fidelity with the RRM-Policy/Group/Member-List wrapper shape)
  uint8_t plmn[3] = {0x00, 0xF1, 0x10};
  auto *memberStruct = rp_structure({rp_item(7, wrapElementFalseOctS(plmn, 3))});
  auto *memberList = rp_list({memberStruct});
  auto *rrmPolicyStruct = rp_structure({rp_item(5, wrapList(memberList))});
  for (const auto &[id, value] : leaves)
    ASN_SEQUENCE_ADD(&rrmPolicyStruct->sequence_of_ranParameters->list, rp_item(id, wrapElementFalseInt(value)));
  auto *groupStruct = rp_structure({rp_item(3, wrapStructure(rrmPolicyStruct))});
  auto *topList = rp_list({groupStruct});

  auto *message = (E2SM_RC_ControlMessage_t *)calloc(1, sizeof(E2SM_RC_ControlMessage_t));
  message->ric_controlMessage_formats.present =
      E2SM_RC_ControlMessage__ric_controlMessage_formats_PR_controlMessage_Format1;
  auto &mfmt1 = message->ric_controlMessage_formats.choice.controlMessage_Format1;
  auto *topItem = (E2SM_RC_ControlMessage_Format1_Item_t *)calloc(1, sizeof(E2SM_RC_ControlMessage_Format1_Item_t));
  topItem->ranParameter_ID = 1;
  topItem->ranParameter_valueType = wrapList(topList);
  ASN_SEQUENCE_ADD(&mfmt1.ranP_List.list, topItem);

  long messageLen = encode_and_release(&asn_DEF_E2SM_RC_ControlMessage, message, message_buf_out);
  ASN_STRUCT_FREE(asn_DEF_E2SM_RC_ControlMessage, message);
  if (messageLen < 0) {
    free(*header_buf_out);
    *header_buf_out = nullptr;
    return 0;
  }

  *header_len_out = headerLen;
  *message_len_out = messageLen;
  return 1;
}

}  // namespace

int rc_bridge_encode_control_request_style2(long mac_node_id,
                                             int min_prb_ratio,
                                             int max_prb_ratio,
                                             int dedicated_prb_ratio,
                                             uint8_t **header_buf_out, long *header_len_out,
                                             uint8_t **message_buf_out, long *message_len_out) {
  return encode_rrm_policy(mac_node_id, {{11, min_prb_ratio}, {12, max_prb_ratio}, {13, dedicated_prb_ratio}},
                           header_buf_out, header_len_out, message_buf_out, message_len_out);
}

int rc_bridge_encode_control_request_drb(long mac_node_id, int drb_id,
                                         int min_permille, int max_permille, int dedicated_permille,
                                         uint8_t **header_buf_out, long *header_len_out,
                                         uint8_t **message_buf_out, long *message_len_out) {
  return encode_rrm_policy(mac_node_id,
                           {{1001, drb_id}, {1002, min_permille}, {1003, max_permille}, {1004, dedicated_permille}},
                           header_buf_out, header_len_out, message_buf_out, message_len_out);
}

long rc_bridge_ran_function_description(uint8_t **out_buf) {
  auto *desc = (E2SM_RC_RANFunctionDefinition_t *)calloc(1, sizeof(E2SM_RC_RANFunctionDefinition_t));

  desc->ranFunction_Name = (RANfunction_Name_t *)calloc(1, sizeof(RANfunction_Name_t));
  set_printable_string(&desc->ranFunction_Name->ranFunction_ShortName, "ORAN-E2SM-RC");
  set_printable_string(&desc->ranFunction_Name->ranFunction_E2SM_OID, "OID123");
  set_printable_string(&desc->ranFunction_Name->ranFunction_Description, "RC control (SIMU5G)");

  desc->ranFunctionDefinition_Control =
      (RANFunctionDefinition_Control_t *)calloc(1, sizeof(RANFunctionDefinition_Control_t));

  auto *styleItem = (RANFunctionDefinition_Control_Item_t *)calloc(1, sizeof(RANFunctionDefinition_Control_Item_t));
  styleItem->ric_ControlStyle_Type = 2;
  set_printable_string(&styleItem->ric_ControlStyle_Name, "RRM Policy Ratio Control");
  styleItem->ric_ControlHeaderFormat_Type = 1;
  styleItem->ric_ControlMessageFormat_Type = 1;
  styleItem->ric_ControlOutcomeFormat_Type = 1;

  styleItem->ric_ControlAction_List =
      (decltype(styleItem->ric_ControlAction_List))calloc(1, sizeof(*styleItem->ric_ControlAction_List));
  auto *actionItem = (RANFunctionDefinition_Control_Action_Item_t *)calloc(
      1, sizeof(RANFunctionDefinition_Control_Action_Item_t));
  actionItem->ric_ControlAction_ID = 6;
  set_printable_string(&actionItem->ric_ControlAction_Name, "RRM Policy Ratio (SIMU5G per-UE PRB quota)");
  ASN_SEQUENCE_ADD(&styleItem->ric_ControlAction_List->list, actionItem);

  ASN_SEQUENCE_ADD(&desc->ranFunctionDefinition_Control->ric_ControlStyle_List.list, styleItem);

  return encode_and_release(&asn_DEF_E2SM_RC_RANFunctionDefinition, desc, out_buf);
}

namespace {

// Decodes header + message and looks up nIds integer leaves by RANParameter-ID; false if any is missing.
bool decode_rrm_policy(const uint8_t *header_buf, long header_len, const uint8_t *message_buf, long message_len,
                       long *mac_node_id_out, const long *ids, int nIds, long *values) {
  // Same defensive try-Aligned-then-Unaligned pattern already established
  // for E2SM-KPM ActionDefinition decode (decode_e2sm_kpm_action_definition)
  // -- the reference xApp's asn1tools-based E2SM-RC packer's actual wire
  // encoding hasn't been independently re-verified for this new service
  // model, so don't assume it matches the spec-correct Aligned PER this
  // E2 Node's own encoders use.
  E2SM_RC_ControlHeader_t *header = nullptr;
  asn_dec_rval_t hrval{};
  for (asn_transfer_syntax syntax : {ATS_ALIGNED_BASIC_PER, ATS_UNALIGNED_BASIC_PER}) {
    if (header != nullptr) {
      ASN_STRUCT_FREE(asn_DEF_E2SM_RC_ControlHeader, header);
      header = nullptr;
    }
    header = (E2SM_RC_ControlHeader_t *)calloc(1, sizeof(E2SM_RC_ControlHeader_t));
    hrval = asn_decode(nullptr, syntax, &asn_DEF_E2SM_RC_ControlHeader, (void **)&header,
                        header_buf, (size_t)header_len);
    if (hrval.code == RC_OK) break;
  }
  if (hrval.code != RC_OK) {
    if (header != nullptr) ASN_STRUCT_FREE(asn_DEF_E2SM_RC_ControlHeader, header);
    return 0;
  }

  bool headerOk = false;
  long macNodeId = 0;
  if (header->ric_controlHeader_formats.present ==
      E2SM_RC_ControlHeader__ric_controlHeader_formats_PR_controlHeader_Format1) {
    auto &fmt1 = header->ric_controlHeader_formats.choice.controlHeader_Format1;
    if (fmt1.ric_Style_Type == 2 && fmt1.ric_ControlAction_ID == 6 &&
        fmt1.ueID != nullptr && fmt1.ueID->present == UEID_PR_gNB_DU_UEID &&
        fmt1.ueID->choice.gNB_DU_UEID != nullptr) {
      macNodeId = (long)fmt1.ueID->choice.gNB_DU_UEID->gNB_CU_UE_F1AP_ID;
      headerOk = true;
    }
  }
  ASN_STRUCT_FREE(asn_DEF_E2SM_RC_ControlHeader, header);
  if (!headerOk) return 0;

  E2SM_RC_ControlMessage_t *message = nullptr;
  asn_dec_rval_t mrval{};
  for (asn_transfer_syntax syntax : {ATS_ALIGNED_BASIC_PER, ATS_UNALIGNED_BASIC_PER}) {
    if (message != nullptr) {
      ASN_STRUCT_FREE(asn_DEF_E2SM_RC_ControlMessage, message);
      message = nullptr;
    }
    message = (E2SM_RC_ControlMessage_t *)calloc(1, sizeof(E2SM_RC_ControlMessage_t));
    mrval = asn_decode(nullptr, syntax, &asn_DEF_E2SM_RC_ControlMessage, (void **)&message,
                        message_buf, (size_t)message_len);
    if (mrval.code == RC_OK) break;
  }
  if (mrval.code != RC_OK) {
    if (message != nullptr) ASN_STRUCT_FREE(asn_DEF_E2SM_RC_ControlMessage, message);
    return 0;
  }

  int found = 0;
  if (message->ric_controlMessage_formats.present ==
      E2SM_RC_ControlMessage__ric_controlMessage_formats_PR_controlMessage_Format1) {
    auto &fmt1 = message->ric_controlMessage_formats.choice.controlMessage_Format1;

    // Format1's own ranP_List uses a distinct (but field-identical) Item
    // type from RANParameter-STRUCTURE-Item; wrap each top-level item's
    // valueType the same way findValueInt() walks nested structures.
    for (int k = 0; k < nIds; k++) {
      bool have = false;
      for (int i = 0; i < fmt1.ranP_List.list.count && !have; i++) {
        E2SM_RC_ControlMessage_Format1_Item_t *item = fmt1.ranP_List.list.array[i];
        if (item == nullptr || item->ranParameter_valueType == nullptr) continue;
        if (item->ranParameter_valueType->present == RANParameter_ValueType_PR_ranP_Choice_Structure) {
          auto *st = item->ranParameter_valueType->choice.ranP_Choice_Structure;
          if (st != nullptr) have = findValueInt(st->ranParameter_Structure, ids[k], &values[k]);
        } else if (item->ranParameter_valueType->present == RANParameter_ValueType_PR_ranP_Choice_List) {
          auto *l = item->ranParameter_valueType->choice.ranP_Choice_List;
          if (l == nullptr || l->ranParameter_List == nullptr) continue;
          auto &sublist = l->ranParameter_List->list_of_ranParameter.list;
          for (int j = 0; j < sublist.count && !have; j++) have = findValueInt(sublist.array[j], ids[k], &values[k]);
        }
      }
      if (have) found++;
    }
  }
  ASN_STRUCT_FREE(asn_DEF_E2SM_RC_ControlMessage, message);
  if (found != nIds) return false;
  *mac_node_id_out = macNodeId;
  return true;
}

}  // namespace

int rc_bridge_decode_control_request(const uint8_t *header_buf, long header_len,
                                     const uint8_t *message_buf, long message_len,
                                     long *mac_node_id_out,
                                     int *min_prb_ratio_out, int *max_prb_ratio_out,
                                     int *dedicated_prb_ratio_out) {
  const long ids[3] = {11, 12, 13};
  long v[3];
  if (!decode_rrm_policy(header_buf, header_len, message_buf, message_len, mac_node_id_out, ids, 3, v)) return 0;
  *min_prb_ratio_out = (int)v[0];
  *max_prb_ratio_out = (int)v[1];
  *dedicated_prb_ratio_out = (int)v[2];
  return 1;
}

int rc_bridge_decode_control_request_drb(const uint8_t *header_buf, long header_len,
                                         const uint8_t *message_buf, long message_len,
                                         long *mac_node_id_out, int *drb_id_out,
                                         int *min_permille_out, int *max_permille_out,
                                         int *dedicated_permille_out) {
  const long ids[4] = {1001, 1002, 1003, 1004};
  long v[4];
  if (!decode_rrm_policy(header_buf, header_len, message_buf, message_len, mac_node_id_out, ids, 4, v)) return 0;
  *drb_id_out = (int)v[0];
  *min_permille_out = (int)v[1];
  *max_permille_out = (int)v[2];
  *dedicated_permille_out = (int)v[3];
  return 1;
}
