
/*****************************************************************************
#                                                                            *
# Copyright 2020 AT&T Intellectual Property                                  *
# Copyright (c) 2020 Samsung Electronics Co., Ltd. All Rights Reserved.      *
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

#ifndef ENCODE_E2APV1_HPP
#define ENCODE_E2APV1_HPP

#include <vector>


extern "C" {

#include "E2AP-PDU.h"
#include "OCTET_STRING.h"
#include "PrintableString.h"
}

namespace encoding {

  struct ran_func_info {
    long ranFunctionId;
    OCTET_STRING_t *ranFunctionDesc;
    long ranFunctionRev;
    PrintableString_t *ranFunctionOId;
  };
  
  long get_function_id_from_subscription(E2AP_PDU_t *e2ap_pdu);

  long get_function_id_from_control_request(E2AP_PDU_t *e2ap_pdu);

  void buildSubsReq(E2AP_PDU_t *pdu);
  
  void generate_e2apv1_setup_request_parameterized(E2AP_PDU_t *setup_req_pdu, std::vector<ran_func_info> all_funcs, uint8_t *gnb_id, uint8_t *plmn_id);
  
  void generate_e2apv1_setup_response(E2AP_PDU_t *setup_resp_pdu);
  
  void generate_e2apv1_subscription_request(E2AP_PDU_t *sub_req_pdu);

  // RIC SUBSCRIPTION REQUEST (client/RIC side): builds a real, spec-shaped
  // subscription for a single report style/action, targeting whichever
  // RANfunctionID/actionDefinition the caller supplies (e.g. E2SM-KPM
  // Style 2 via kpm_bridge_encode_action_definition_style2). Mirrors
  // generate_e2apv1_control_request_parameterized's pattern -- write from
  // scratch, don't extend generate_e2apv1_subscription_request above (an
  // old, unrelated, never-validated stub with real bugs of its own; see
  // Simu5G/doc/fixes for the RIC CONTROL request encoder this mirrors).
  void generate_e2apv1_subscription_request_parameterized(E2AP_PDU *e2ap_pdu, long reqRequestorId, long reqInstanceId,
                                                            long ranFunctionId, long ricActionId,
                                                            uint8_t *event_trigger_buf, int event_trigger_len,
                                                            uint8_t *action_def_buf, int action_def_len);
  
  void generate_e2apv1_subscription_response(E2AP_PDU_t *sub_resp_pdu, E2AP_PDU_t *sub_req_pdu);
  
  void generate_e2apv1_subscription_response_success(E2AP_PDU *e2ap_pdu, long reqActionIdsAccepted[], long reqActionIdsRejected[], int accept_size, int reject_size, long reqRequestorId, long reqInstanceId);

  // RIC CONTROL REQUEST (client/RIC side): builds the InitiatingMessage a
  // real xApp/RIC would send to trigger a control action. Mirrors
  // generate_e2apv1_control_acknowledge/_failure below (E2 Node's response
  // side) and generate_e2apv1_indication_request_parameterized (OCTET
  // STRING IE handling). RICcontrolAckRequest is OPTIONAL in the spec --
  // pass has_ack_request=false to omit it.
  void generate_e2apv1_control_request_parameterized(E2AP_PDU *e2ap_pdu, long reqRequestorId, long reqInstanceId, long ranFunctionId, uint8_t *ctrl_header_buf, int header_length, uint8_t *ctrl_message_buf, int message_length, bool has_ack_request, long ack_request);

  // RIC CONTROL: on success, only RICrequestID + RANfunctionID are populated
  // (RICcontrolOutcome is optional in our E2AP module and left out for now).
  void generate_e2apv1_control_acknowledge(E2AP_PDU *e2ap_pdu, long reqRequestorId, long reqInstanceId, long ranFunctionId);

  // On failure, Cause is mandatory. cause is always the Cause-RICrequest
  // CHOICE arm (CauseRICrequest_t values, e.g. CauseRICrequest_control_message_invalid)
  // -- the only category relevant to a control request this E2 Node can't
  // service, same fit already used for subscription-reject (see
  // generate_e2apv1_subscription_response_success).
  void generate_e2apv1_control_failure(E2AP_PDU *e2ap_pdu, long reqRequestorId, long reqInstanceId, long ranFunctionId, long cause);

  void generate_e2apv1_indication_request_parameterized(E2AP_PDU *e2ap_pdu, long requestorId, long instanceId, long ranFunctionId, long actionId, long seqNum, uint8_t *ind_header_buf, int header_length, uint8_t *ind_message_buf, int message_length);
  
  void generate_e2apv1_service_update(E2AP_PDU_t *e2ap_pdu, std::vector<ran_func_info> all_funcs);

  void generate_e2apv2_config_update(E2AP_PDU_t *e2ap_edu);

  void generate_e2apv2_reset_request(E2AP_PDU_t *e2ap_pdu);

  void generate_e2apv2_reset_response(E2AP_PDU_t *e2ap_pdu);
}

#endif
