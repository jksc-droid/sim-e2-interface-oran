/*****************************************************************************
#                                                                            *
# Copyright 2020 AT&T Intellectual Property                                  *
#                                                                            *
# Licensed under the Apache License, Version 2.0 (the "License");            *
# you may not use this file except in compliance with the License.           *
# You may obtain a copy of the License at                                    *
#                                                                            *
#      http://www.apache.org/licenses/LICENSE-2.0                            *
#                                                                            *
# Unless required by applicable law or agreed to in writing, software        *
# distributed under the License is distributed on an "AS IS" BASIS,          *
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.   *
# See the License for the specific language governing permissions and        *
# limitations under the License.                                             *
#                                                                            *
******************************************************************************/

#include <stdio.h>
#include <string.h>

#include "encode_kpm.hpp"

extern "C" {
  #include "MeasurementLabel.h"
  #include "UEID.h"
}

static void set_printable_string(PrintableString_t *dst, const char *str) {
  size_t len = strlen(str);
  dst->buf = (uint8_t *)calloc(len ? len : 1, 1);
  memcpy(dst->buf, str, len);
  dst->size = len;
}

static void add_meas_action_item(MeasurementInfo_Action_List_t *list, const char *name) {
  auto *item = (MeasurementInfo_Action_Item_t *)calloc(1, sizeof(MeasurementInfo_Action_Item_t));
  set_printable_string(&item->measName, name);
  ASN_SEQUENCE_ADD(&list->list, item);
}

// Shared by encode_kpm_indication_message_generic and
// encode_kpm_action_definition_style2 -- both build a MeasurementInfoList
// from a name list the same way (by-name MeasurementType, "no label").
static MeasurementInfoList_t *build_meas_info_list(const std::vector<std::string> &measNames) {
  auto *list = (MeasurementInfoList_t *)calloc(1, sizeof(MeasurementInfoList_t));
  for (const auto &name : measNames) {
    auto *infoItem = (MeasurementInfoItem_t *)calloc(1, sizeof(MeasurementInfoItem_t));
    infoItem->measType = (MeasurementType_t *)calloc(1, sizeof(MeasurementType_t));
    infoItem->measType->present = MeasurementType_PR_measName;
    set_printable_string(&infoItem->measType->choice.measName, name.c_str());

    auto *labelItem = (LabelInfoItem_t *)calloc(1, sizeof(LabelInfoItem_t));
    labelItem->measLabel = (MeasurementLabel_t *)calloc(1, sizeof(MeasurementLabel_t));
    labelItem->measLabel->noLabel = (long *)calloc(1, sizeof(long));
    *labelItem->measLabel->noLabel = MeasurementLabel__noLabel_true;
    infoItem->labelInfoList = (LabelInfoList_t *)calloc(1, sizeof(LabelInfoList_t));
    ASN_SEQUENCE_ADD(&infoItem->labelInfoList->list, labelItem);

    ASN_SEQUENCE_ADD(&list->list, infoItem);
  }
  return list;
}

void encode_kpm_function_description(E2SM_KPM_RANfunction_Description_t *ranfunc_desc) {
  ASN_STRUCT_RESET(asn_DEF_E2SM_KPM_RANfunction_Description, ranfunc_desc);

  ranfunc_desc->ranFunction_Name = (RANfunction_Name_t *)calloc(1, sizeof(RANfunction_Name_t));
  set_printable_string(&ranfunc_desc->ranFunction_Name->ranFunction_ShortName, "ORAN-E2SM-KPM");
  set_printable_string(&ranfunc_desc->ranFunction_Name->ranFunction_E2SM_OID, "OID123");
  set_printable_string(&ranfunc_desc->ranFunction_Name->ranFunction_Description, "KPM monitor");
  static long inst = 1;
  ranfunc_desc->ranFunction_Name->ranFunction_Instance = &inst;

  // Single event trigger style: periodic report (format 1, no per-style
  // variation needed -- both report styles below reuse it).
  auto *trigger_style = (RIC_EventTriggerStyle_Item_t *)calloc(1, sizeof(RIC_EventTriggerStyle_Item_t));
  trigger_style->ric_EventTriggerStyle_Type = 1;
  set_printable_string(&trigger_style->ric_EventTriggerStyle_Name, "Periodic report");
  trigger_style->ric_EventTriggerFormat_Type = 1;

  ranfunc_desc->ric_EventTriggerStyle_List =
    (decltype(ranfunc_desc->ric_EventTriggerStyle_List))calloc(1, sizeof(*ranfunc_desc->ric_EventTriggerStyle_List));
  ASN_SEQUENCE_ADD(&ranfunc_desc->ric_EventTriggerStyle_List->list, trigger_style);

  // Style 1: cell-level PRB usage (matches what the E2 Agent already
  // reports today, just re-encoded against v4.00's generic MeasurementData
  // model instead of the v01.02 O-DU PM container tree).
  auto *report_style1 = (RIC_ReportStyle_Item_t *)calloc(1, sizeof(RIC_ReportStyle_Item_t));
  report_style1->ric_ReportStyle_Type = 1;
  set_printable_string(&report_style1->ric_ReportStyle_Name, "Cell PRB usage (SIMU5G)");
  report_style1->ric_ActionFormat_Type = 1;
  report_style1->ric_IndicationHeaderFormat_Type = 1;
  report_style1->ric_IndicationMessageFormat_Type = 1;
  report_style1->measInfo_Action_List =
    (MeasurementInfo_Action_List_t *)calloc(1, sizeof(MeasurementInfo_Action_List_t));
  add_meas_action_item(report_style1->measInfo_Action_List, "RRU.PrbUsedDl");
  add_meas_action_item(report_style1->measInfo_Action_List, "RRU.PrbUsedUl");

  // Style 2: per-UE non-GBR delay/PDR. Subscribed via ActionDefinition-
  // Format2 (ric_ActionFormat_Type=2), which carries the target UEID; the
  // indication itself is still IndicationMessage-Format1 (see
  // encode_kpm_indication_message_generic). "SIMU5G.*" measurement names
  // are a vendor extension of this project -- there's no standard O-RAN
  // name for non-GBR delay/PDR measured this way.
  auto *report_style2 = (RIC_ReportStyle_Item_t *)calloc(1, sizeof(RIC_ReportStyle_Item_t));
  report_style2->ric_ReportStyle_Type = 2;
  set_printable_string(&report_style2->ric_ReportStyle_Name, "Per-UE non-GBR delay/PDR (SIMU5G)");
  report_style2->ric_ActionFormat_Type = 2;
  report_style2->ric_IndicationHeaderFormat_Type = 1;
  report_style2->ric_IndicationMessageFormat_Type = 1;
  report_style2->measInfo_Action_List =
    (MeasurementInfo_Action_List_t *)calloc(1, sizeof(MeasurementInfo_Action_List_t));
  add_meas_action_item(report_style2->measInfo_Action_List, "SIMU5G.NonGbrDelayDl");
  add_meas_action_item(report_style2->measInfo_Action_List, "SIMU5G.NonGbrDelayUl");
  add_meas_action_item(report_style2->measInfo_Action_List, "SIMU5G.NonGbrPdrDl");
  add_meas_action_item(report_style2->measInfo_Action_List, "SIMU5G.NonGbrPdrUl");
  // QFI of the UE's default DRB (SDAP/DrbTable) -- -1 when unavailable
  // (hasSdap=false, or no default DRB/QFI configured for this UE), same
  // "no data" convention as the GBR fields elsewhere in this project.
  add_meas_action_item(report_style2->measInfo_Action_List, "SIMU5G.Qfi");

  ranfunc_desc->ric_ReportStyle_List =
    (decltype(ranfunc_desc->ric_ReportStyle_List))calloc(1, sizeof(*ranfunc_desc->ric_ReportStyle_List));
  ASN_SEQUENCE_ADD(&ranfunc_desc->ric_ReportStyle_List->list, report_style1);
  ASN_SEQUENCE_ADD(&ranfunc_desc->ric_ReportStyle_List->list, report_style2);

  // Vendor style: table with one row per DRB of the cell (see KPM_BRIDGE_STYLE_CELL_DRB in kpm_bridge.h)
  auto *report_style_drb = (RIC_ReportStyle_Item_t *)calloc(1, sizeof(RIC_ReportStyle_Item_t));
  report_style_drb->ric_ReportStyle_Type = 101;
  set_printable_string(&report_style_drb->ric_ReportStyle_Name, "Cell DRB table (SIMU5G)");
  report_style_drb->ric_ActionFormat_Type = 1;
  report_style_drb->ric_IndicationHeaderFormat_Type = 1;
  report_style_drb->ric_IndicationMessageFormat_Type = 1;
  report_style_drb->measInfo_Action_List =
    (MeasurementInfo_Action_List_t *)calloc(1, sizeof(MeasurementInfo_Action_List_t));
  add_meas_action_item(report_style_drb->measInfo_Action_List, "SIMU5G.Drb.TimeMs");
  ASN_SEQUENCE_ADD(&ranfunc_desc->ric_ReportStyle_List->list, report_style_drb);
}

void encode_e2sm_kpm_indication_header(E2SM_KPM_IndicationHeader_t *ihead, const char *sender_name) {
  ASN_STRUCT_RESET(asn_DEF_E2SM_KPM_IndicationHeader, ihead);
  ihead->indicationHeader_formats.present =
    E2SM_KPM_IndicationHeader__indicationHeader_formats_PR_indicationHeader_Format1;
  auto &fmt1 = ihead->indicationHeader_formats.choice.indicationHeader_Format1;

  // TimeStamp is a mandatory 8-byte OCTET STRING; this layer has no
  // wall-clock/sim-time source of its own, so it's left as a documented
  // placeholder (zero-filled), same spirit as the other un-modeled fields
  // below.
  fmt1.colletStartTime.buf = (uint8_t *)calloc(8, 1);
  fmt1.colletStartTime.size = 8;

  fmt1.senderName = (PrintableString_t *)calloc(1, sizeof(PrintableString_t));
  set_printable_string(fmt1.senderName, sender_name);

  fmt1.senderType = (PrintableString_t *)calloc(1, sizeof(PrintableString_t));
  set_printable_string(fmt1.senderType, "E2 Node");

  fmt1.vendorName = (PrintableString_t *)calloc(1, sizeof(PrintableString_t));
  set_printable_string(fmt1.vendorName, "SIMU5G");
}

void encode_kpm_indication_message_generic(E2SM_KPM_IndicationMessage_t *msg,
                                            const std::vector<std::string> &measNames,
                                            const std::vector<long> &values,
                                            unsigned long granularity_period_ms) {
  ASN_STRUCT_RESET(asn_DEF_E2SM_KPM_IndicationMessage, msg);
  msg->indicationMessage_formats.present =
    E2SM_KPM_IndicationMessage__indicationMessage_formats_PR_indicationMessage_Format1;
  auto &fmt1 = msg->indicationMessage_formats.choice.indicationMessage_Format1;

  // "No label" -- the subscription itself (cell-wide for Style 1, UE-scoped
  // via ActionDefinition-Format2.ueID for Style 2) already carries the
  // scope, so no per-measurement label is needed here.
  fmt1.measInfoList = build_meas_info_list(measNames);

  fmt1.granulPeriod = (GranularityPeriod_t *)calloc(1, sizeof(GranularityPeriod_t));
  *fmt1.granulPeriod = granularity_period_ms;

  fmt1.measData = (MeasurementData_t *)calloc(1, sizeof(MeasurementData_t));
  auto *dataItem = (MeasurementDataItem_t *)calloc(1, sizeof(MeasurementDataItem_t));
  dataItem->measRecord = (MeasurementRecord_t *)calloc(1, sizeof(MeasurementRecord_t));
  for (long v : values) {
    auto *recItem = (MeasurementRecordItem_t *)calloc(1, sizeof(MeasurementRecordItem_t));
    recItem->present = MeasurementRecordItem_PR_integer;
    recItem->choice.integer = (unsigned long)v;
    ASN_SEQUENCE_ADD(&dataItem->measRecord->list, recItem);
  }
  ASN_SEQUENCE_ADD(&fmt1.measData->list, dataItem);
}

int decode_e2sm_kpm_action_definition(const uint8_t *buf, size_t len, long *mac_node_id_out) {
  // The O-RAN standard (and this project's own encoders) use Aligned PER
  // throughout, but not every xApp/tool agrees: the oran-sc-ric reference
  // xApp encodes RIC subscriptions via Python's asn1tools with its 'per'
  // codec, which is actually *Unaligned* PER (confirmed live: a Format1/
  // Format2 ActionDefinition from that xApp fails to decode as Aligned PER
  // but succeeds as Unaligned PER). Try Aligned first (the spec-correct
  // encoding, e.g. from a future Simu5G-side xApp or C++ tooling), then
  // fall back to Unaligned so the reference Python xApp keeps working.
  E2SM_KPM_ActionDefinition_t *actionDef = nullptr;
  asn_dec_rval_t rval{};
  for (asn_transfer_syntax syntax : {ATS_ALIGNED_BASIC_PER, ATS_UNALIGNED_BASIC_PER}) {
    if (actionDef != nullptr) {
      ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_ActionDefinition, actionDef);
      actionDef = nullptr;
    }
    actionDef = (E2SM_KPM_ActionDefinition_t *)calloc(1, sizeof(E2SM_KPM_ActionDefinition_t));
    rval = asn_decode(nullptr, syntax, &asn_DEF_E2SM_KPM_ActionDefinition, (void **)&actionDef, buf, len);
    if (rval.code == RC_OK) break;
  }
  if (rval.code != RC_OK) {
    if (actionDef != nullptr) ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_ActionDefinition, actionDef);
    return 0;
  }

  int style = 0;
  switch (actionDef->actionDefinition_formats.present) {
    case E2SM_KPM_ActionDefinition__actionDefinition_formats_PR_actionDefinition_Format1: {
      style = 1;
      // "SIMU5G.Drb.*" names select the vendor cell DRB table (KPM_BRIDGE_STYLE_CELL_DRB in kpm_bridge.h)
      auto *info = actionDef->actionDefinition_formats.choice.actionDefinition_Format1.measInfoList;
      if (info != nullptr && info->list.count > 0 && info->list.array[0]->measType != nullptr &&
          info->list.array[0]->measType->present == MeasurementType_PR_measName) {
        const auto &n = info->list.array[0]->measType->choice.measName;
        if (std::string((const char *)n.buf, n.size).rfind("SIMU5G.Drb.", 0) == 0)
          style = 101;
      }
      break;
    }
    case E2SM_KPM_ActionDefinition__actionDefinition_formats_PR_actionDefinition_Format2: {
      auto &fmt2 = actionDef->actionDefinition_formats.choice.actionDefinition_Format2;
      // UE identity convention: the xApp addresses a UE by putting its
      // Simu5G MacNodeId in ueID.gNB-DU-UEID.gNB-CU-UE-F1AP-ID -- this
      // matches the reference xApp's own UEID packing
      // (e2sm_kpm_packer.py::_pack_ue_id_list, unmodified), which uses
      // 'gNB-DU-UEID' with a plain F1AP-ID integer rather than the
      // core-network-heavy 'gNB-UEID' (mandatory AMF-UE-NGAP-ID/GUAMI that
      // Simu5G, with no AMF/NGAP modeled, has no real value for).
      if (fmt2.ueID != nullptr && fmt2.ueID->present == UEID_PR_gNB_DU_UEID &&
          fmt2.ueID->choice.gNB_DU_UEID != nullptr) {
        *mac_node_id_out = (long)fmt2.ueID->choice.gNB_DU_UEID->gNB_CU_UE_F1AP_ID;
        style = 2;
      }
      break;
    }
    default:
      break;
  }

  ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_ActionDefinition, actionDef);
  return style;
}

void encode_kpm_action_definition_style2(E2SM_KPM_ActionDefinition_t *actionDef, long mac_node_id,
                                          const std::vector<std::string> &measNames,
                                          unsigned long granularity_period_ms) {
  ASN_STRUCT_RESET(asn_DEF_E2SM_KPM_ActionDefinition, actionDef);
  actionDef->ric_Style_Type = 2;
  actionDef->actionDefinition_formats.present =
    E2SM_KPM_ActionDefinition__actionDefinition_formats_PR_actionDefinition_Format2;
  auto &fmt2 = actionDef->actionDefinition_formats.choice.actionDefinition_Format2;

  // Same ueID convention as decode_e2sm_kpm_action_definition's Format2
  // branch above (gNB-DU-UEID.gNB-CU-UE-F1AP-ID).
  fmt2.ueID = (UEID_t *)calloc(1, sizeof(UEID_t));
  fmt2.ueID->present = UEID_PR_gNB_DU_UEID;
  fmt2.ueID->choice.gNB_DU_UEID = (UEID_GNB_DU_t *)calloc(1, sizeof(UEID_GNB_DU_t));
  fmt2.ueID->choice.gNB_DU_UEID->gNB_CU_UE_F1AP_ID = (GNB_CU_UE_F1AP_ID_t)mac_node_id;

  // subscriptInfo is mandatory (E2SM-KPM-ActionDefinition-Format2 ::= { ueID
  // UEID, subscriptInfo E2SM-KPM-ActionDefinition-Format1, ... }) even
  // though decode_e2sm_kpm_action_definition never reads its content --
  // must still be populated with something valid or aper_encode refuses.
  fmt2.subscriptInfo =
    (E2SM_KPM_ActionDefinition_Format1_t *)calloc(1, sizeof(E2SM_KPM_ActionDefinition_Format1_t));
  fmt2.subscriptInfo->measInfoList = build_meas_info_list(measNames);
  // Unlike IndicationMessage-Format1's granulPeriod (a pointer, see
  // encode_kpm_indication_message_generic above), ActionDefinition-Format1's
  // granulPeriod is a plain scalar in this generated tree -- no calloc/deref.
  fmt2.subscriptInfo->granulPeriod = granularity_period_ms;
}

bool decode_kpm_indication_message_generic(const uint8_t *buf, size_t len, const std::vector<std::string> &measNames,
                                            std::vector<long> *outValues) {
  // Same defensive Aligned-then-Unaligned pattern as
  // decode_e2sm_kpm_action_definition -- this decoder may run against
  // indications this bridge itself encoded (always Aligned) or, in
  // principle, against a third-party sender.
  E2SM_KPM_IndicationMessage_t *msg = nullptr;
  asn_dec_rval_t rval{};
  for (asn_transfer_syntax syntax : {ATS_ALIGNED_BASIC_PER, ATS_UNALIGNED_BASIC_PER}) {
    if (msg != nullptr) {
      ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_IndicationMessage, msg);
      msg = nullptr;
    }
    msg = (E2SM_KPM_IndicationMessage_t *)calloc(1, sizeof(E2SM_KPM_IndicationMessage_t));
    rval = asn_decode(nullptr, syntax, &asn_DEF_E2SM_KPM_IndicationMessage, (void **)&msg, buf, len);
    if (rval.code == RC_OK) break;
  }
  if (rval.code != RC_OK) {
    if (msg != nullptr) ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_IndicationMessage, msg);
    return false;
  }

  bool ok = false;
  if (msg->indicationMessage_formats.present ==
          E2SM_KPM_IndicationMessage__indicationMessage_formats_PR_indicationMessage_Format1 &&
      msg->indicationMessage_formats.choice.indicationMessage_Format1.measInfoList != nullptr &&
      msg->indicationMessage_formats.choice.indicationMessage_Format1.measData != nullptr &&
      msg->indicationMessage_formats.choice.indicationMessage_Format1.measData->list.count > 0) {
    auto &fmt1 = msg->indicationMessage_formats.choice.indicationMessage_Format1;
    MeasurementDataItem_t *dataItem = fmt1.measData->list.array[0];

    // encode_kpm_indication_message_generic builds measInfoList[i] and
    // measRecord[i] in lockstep (same index i for a name and its value), so
    // once a requested name is found at position i, its value lives at
    // measRecord[i] too -- no separate index bookkeeping needed.
    std::vector<long> values(measNames.size());
    std::vector<bool> found(measNames.size(), false);
    int foundCount = 0;
    for (int i = 0; i < fmt1.measInfoList->list.count && foundCount < (int)measNames.size(); i++) {
      MeasurementInfoItem_t *item = fmt1.measInfoList->list.array[i];
      if (item == nullptr || item->measType == nullptr || item->measType->present != MeasurementType_PR_measName)
        continue;
      std::string name((const char *)item->measType->choice.measName.buf, item->measType->choice.measName.size);

      for (size_t j = 0; j < measNames.size(); j++) {
        if (found[j] || measNames[j] != name)
          continue;
        if (i >= dataItem->measRecord->list.count)
          continue;
        MeasurementRecordItem_t *rec = dataItem->measRecord->list.array[i];
        if (rec == nullptr || rec->present != MeasurementRecordItem_PR_integer)
          continue;
        values[j] = (long)rec->choice.integer;
        found[j] = true;
        foundCount++;
        break;
      }
    }
    if (foundCount == (int)measNames.size()) {
      *outValues = values;
      ok = true;
    }
  }

  ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_IndicationMessage, msg);
  return ok;
}

void encode_kpm_indication_message_table(E2SM_KPM_IndicationMessage_t *msg, const std::vector<std::string> &measNames,
                                          const long long *values, int nRows, unsigned long granularity_period_ms) {
  ASN_STRUCT_RESET(asn_DEF_E2SM_KPM_IndicationMessage, msg);
  msg->indicationMessage_formats.present =
    E2SM_KPM_IndicationMessage__indicationMessage_formats_PR_indicationMessage_Format1;
  auto &fmt1 = msg->indicationMessage_formats.choice.indicationMessage_Format1;
  fmt1.measInfoList = build_meas_info_list(measNames);
  fmt1.granulPeriod = (GranularityPeriod_t *)calloc(1, sizeof(GranularityPeriod_t));
  *fmt1.granulPeriod = granularity_period_ms;
  fmt1.measData = (MeasurementData_t *)calloc(1, sizeof(MeasurementData_t));
  const size_t nCols = measNames.size();
  for (int r = 0; r < nRows; r++) {
    auto *dataItem = (MeasurementDataItem_t *)calloc(1, sizeof(MeasurementDataItem_t));
    dataItem->measRecord = (MeasurementRecord_t *)calloc(1, sizeof(MeasurementRecord_t));
    for (size_t c = 0; c < nCols; c++) {
      long long v = values[r * nCols + c];
      auto *recItem = (MeasurementRecordItem_t *)calloc(1, sizeof(MeasurementRecordItem_t));
      if (v < 0) {
        recItem->present = MeasurementRecordItem_PR_noValue;
      } else {
        recItem->present = MeasurementRecordItem_PR_integer;
        recItem->choice.integer = v > 4294967295LL ? 4294967295UL : (unsigned long)v;  // INTEGER (0..2^32-1)
      }
      ASN_SEQUENCE_ADD(&dataItem->measRecord->list, recItem);
    }
    ASN_SEQUENCE_ADD(&fmt1.measData->list, dataItem);
  }
}

int decode_kpm_indication_message_table(const uint8_t *buf, size_t len, const std::vector<std::string> &measNames,
                                         long long *values, int maxRows) {
  E2SM_KPM_IndicationMessage_t *msg = nullptr;
  asn_dec_rval_t rval = asn_decode(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2SM_KPM_IndicationMessage,
                                   (void **)&msg, buf, len);
  int rows = -1;
  if (rval.code == RC_OK && msg->indicationMessage_formats.present ==
          E2SM_KPM_IndicationMessage__indicationMessage_formats_PR_indicationMessage_Format1) {
    auto &fmt1 = msg->indicationMessage_formats.choice.indicationMessage_Format1;
    const int nCols = (int)measNames.size();
    // Sender and receiver share the same column list: anything else is not this report
    bool ok = fmt1.measInfoList != nullptr && fmt1.measInfoList->list.count == nCols && fmt1.measData != nullptr &&
              fmt1.measData->list.count <= maxRows;
    for (int c = 0; ok && c < nCols; c++) {
      auto *t = fmt1.measInfoList->list.array[c]->measType;
      ok = t != nullptr && t->present == MeasurementType_PR_measName &&
           std::string((const char *)t->choice.measName.buf, t->choice.measName.size) == measNames[c];
    }
    for (int r = 0; ok && r < fmt1.measData->list.count; r++) {
      auto *rec = fmt1.measData->list.array[r]->measRecord;
      ok = rec != nullptr && rec->list.count == nCols;
      for (int c = 0; ok && c < nCols; c++) {
        auto *item = rec->list.array[c];
        values[r * nCols + c] = item->present == MeasurementRecordItem_PR_integer ? (long long)item->choice.integer : -1;
      }
    }
    if (ok) rows = fmt1.measData->list.count;
  }
  if (msg != nullptr) ASN_STRUCT_FREE(asn_DEF_E2SM_KPM_IndicationMessage, msg);
  return rows;
}

void encode_kpm_action_definition_format1(E2SM_KPM_ActionDefinition_t *actionDef, long style,
                                           const std::vector<std::string> &measNames,
                                           unsigned long granularity_period_ms) {
  ASN_STRUCT_RESET(asn_DEF_E2SM_KPM_ActionDefinition, actionDef);
  actionDef->ric_Style_Type = style;
  actionDef->actionDefinition_formats.present =
    E2SM_KPM_ActionDefinition__actionDefinition_formats_PR_actionDefinition_Format1;
  auto &fmt1 = actionDef->actionDefinition_formats.choice.actionDefinition_Format1;
  fmt1.measInfoList = build_meas_info_list(measNames);
  fmt1.granulPeriod = granularity_period_ms;
}
