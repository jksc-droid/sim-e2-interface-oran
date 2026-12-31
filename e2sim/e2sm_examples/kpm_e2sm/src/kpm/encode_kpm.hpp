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

// Rewritten against the E2SM-KPM v4.00 ASN.1 grammar (see
// Simu5G/doc/fixes -- this vendored tree used to target v01.02, which had
// no Format2/per-UE addressing at all). The v01.02 O-DU/O-CU PM-container
// encoders that used to live here are gone; v4.00 uses one generic
// MeasurementInfoList/MeasurementData payload for every report style, so
// Style 1 (cell PRB usage) and Style 2 (per-UE non-GBR delay/PDR) now share
// a single message encoder.

#ifndef ENCODE_KPM_HPP
#define ENCODE_KPM_HPP

#include <string>
#include <vector>

extern "C" {
  #include "asn_application.h"
  #include "E2SM-KPM-RANfunction-Description.h"
  #include "E2SM-KPM-IndicationHeader.h"
  #include "E2SM-KPM-IndicationMessage.h"
  #include "E2SM-KPM-ActionDefinition.h"
}

// Builds the RAN Function Description, advertising Style 1 (cell PRB usage)
// and Style 2 (per-UE non-GBR delay/PDR) -- the two styles this bridge
// actually encodes indications for.
void encode_kpm_function_description(E2SM_KPM_RANfunction_Description_t* ranfunc_desc);

// Builds an IndicationHeader-Format1. v4.00's header carries only
// timestamp/metadata strings -- cell/gNB identity, unlike v01.02, is not
// part of the KPM payload anymore.
void encode_e2sm_kpm_indication_header(E2SM_KPM_IndicationHeader_t *ihead, const char *sender_name);

// Generic IndicationMessage-Format1 encoder: one MeasurementInfoList entry
// (by name, tagged "no label" -- the subscription itself, cell-level for
// Style 1 or UE-scoped for Style 2, already carries the scope) plus one
// MeasurementRecord integer value per name, in the same order.
void encode_kpm_indication_message_generic(E2SM_KPM_IndicationMessage_t *msg,
                                            const std::vector<std::string> &measNames,
                                            const std::vector<long> &values,
                                            unsigned long granularity_period_ms);

// Decodes a RIC Action Definition (as received in a RICsubscriptionRequest)
// to find out which style it's asking for. Returns 1 for Format1 (Style 1,
// cell-level), 2 for Format2 (Style 2, per-UE -- *mac_node_id_out is then
// set from ueID.gNB-DU-UEID.gNB-CU-UE-F1AP-ID, matching the reference
// xApp's own UEID packing), or 0 if the buffer doesn't decode or isn't a
// format this bridge supports.
int decode_e2sm_kpm_action_definition(const uint8_t *buf, size_t len, long *mac_node_id_out);

// Builds an ActionDefinition-Format2 (Style 2, per-UE subscribe request) for
// a RIC/xApp client to send in a RICsubscriptionRequest -- the encode-side
// mirror of decode_e2sm_kpm_action_definition's Format2 branch. ueID uses
// the same gNB-DU-UEID.gNB-CU-UE-F1AP-ID convention. subscriptInfo (an
// ActionDefinition-Format1, mandatory per the E2SM-KPM-IEs module even
// though this bridge's own decoder never reads its content) is populated
// with measNames/granularity_period_ms so the PDU encodes validly.
void encode_kpm_action_definition_style2(E2SM_KPM_ActionDefinition_t *actionDef, long mac_node_id,
                                          const std::vector<std::string> &measNames,
                                          unsigned long granularity_period_ms);

// Decodes an IndicationMessage-Format1 (the wire format both Style 1 and
// Style 2 indications use) back into named values -- the mirror of
// encode_kpm_indication_message_generic. For each name in measNames, looks
// up its position in measInfoList and reads the value at the same position
// in measData's single MeasurementDataItem's measRecord. Returns true only
// if every requested name was found and every corresponding record was a
// MeasurementRecordItem_PR_integer (values are written to *outValues in the
// same order as measNames); false otherwise (outValues left untouched).
bool decode_kpm_indication_message_generic(const uint8_t *buf, size_t len, const std::vector<std::string> &measNames,
                                            std::vector<long> *outValues);

// "Cell DRB table" report of kpm_bridge.h (KPM_BRIDGE_STYLE_CELL_DRB): one MeasurementDataItem per row,
// negative values are sent as noValue and decoded back as -1.
void encode_kpm_indication_message_table(E2SM_KPM_IndicationMessage_t *msg, const std::vector<std::string> &measNames,
                                          const long long *values, int nRows, unsigned long granularity_period_ms);
int decode_kpm_indication_message_table(const uint8_t *buf, size_t len, const std::vector<std::string> &measNames,
                                         long long *values, int maxRows);
void encode_kpm_action_definition_format1(E2SM_KPM_ActionDefinition_t *actionDef, long style,
                                           const std::vector<std::string> &measNames,
                                           unsigned long granularity_period_ms);

#endif
