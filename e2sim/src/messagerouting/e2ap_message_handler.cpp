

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
// <stdexcept> must be included before e2ap_message_handler.hpp: it transitively
// pulls in e2sim_defs.h, whose `#define min(a, b) ...` macro corrupts std::min
// declarations inside STL headers if they are parsed after the macro is defined.
#include <stdexcept>

#include "e2ap_message_handler.hpp"

//#include <iostream>
//#include <vector>

#include "encode_e2apv1.hpp"


#include <unistd.h>

extern "C" {
#include "RICcontrolRequest.h"
#include "ProtocolIE-Field.h"
#include "CauseRICrequest.h"
}

void e2ap_handle_sctp_data(int &socket_fd, sctp_buffer_t &data, bool xmlenc, E2Sim *e2sim)
{
  fprintf(stderr, "in e2ap_handle_sctp_data()\n");
  //decode the data into E2AP-PDU
  E2AP_PDU_t* pdu = (E2AP_PDU_t*)calloc(1, sizeof(E2AP_PDU));
  ASN_STRUCT_RESET(asn_DEF_E2AP_PDU, pdu);

  fprintf(stderr, "decoding...\n");

  asn_transfer_syntax syntax;
  

  syntax = ATS_ALIGNED_BASIC_PER;
  

  fprintf(stderr, "full buffer\n%s\n", data.buffer);
  //  e2ap_asn1c_decode_pdu(pdu, data.buffer, data.len);

  auto rval = asn_decode(nullptr, syntax, &asn_DEF_E2AP_PDU, (void **) &pdu,
		    data.buffer, data.len);
  

  int index = (int)pdu->present;
  fprintf(stderr, "length of data %d\n", rval.consumed);
  fprintf(stderr, "result %d\n", rval.code);
  fprintf(stderr, "index is %d\n", index);

  // rval.code was never checked here -- a PDU that fails to decode (garbage,
  // truncated, or simply the wrong ASN.1 shape) was still dispatched below
  // using whatever partially-populated/zeroed `pdu` asn_decode left behind.
  // procedureCode from such a PDU is meaningless (observed live: 0, the
  // zero-initialized default, routed into the E2setup case) and any IE
  // extraction downstream reads uninitialized/default fields -- e.g. a
  // RANfunctionID of 0 for a control request that was never really
  // addressed to RAN function 0, which then gets echoed back into a
  // response PDU and can violate that field's ASN.1 constraints (observed
  // live: encoding a Cause response with the resulting placeholder function
  // ID crashed "Unable to aper encode").
  if (rval.code != RC_OK) {
    LOG_E("[E2AP] Failed to decode incoming PDU (code=%d, consumed=%zd) -- dropping", rval.code, rval.consumed);
    ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, pdu);
    return;
  }

  fprintf(stderr, "showing xer of data\n");

  xer_fprint(stderr, &asn_DEF_E2AP_PDU, pdu);

  int procedureCode = e2ap_asn1c_get_procedureCode(pdu);
  index = (int)pdu->present;

  LOG_D("[E2AP] Unpacked E2AP-PDU: index = %d, procedureCode = %d\n",
                            index, procedureCode);

  switch(procedureCode)
    {
      
    case ProcedureCode_id_E2setup:
      switch(index)
	{
        case E2AP_PDU_PR_initiatingMessage:
	  e2ap_handle_E2SetupRequest(pdu, socket_fd);
          LOG_I("[E2AP] Received SETUP-REQUEST");
          break;
	  
        case E2AP_PDU_PR_successfulOutcome:
          LOG_I("[E2AP] Received SETUP-RESPONSE-SUCCESS");
          break;
	  
        case E2AP_PDU_PR_unsuccessfulOutcome:
          LOG_I("[E2AP] Received SETUP-RESPONSE-FAILURE");
          break;
	  
        default:
          LOG_E("[E2AP] Invalid message index=%d in E2AP-PDU", index);
          break;
	}
      break;    
      
    case ProcedureCode_id_Reset: //reset = 7
      switch(index)
	{
        case E2AP_PDU_PR_initiatingMessage:
          LOG_I("[E2AP] Received RESET-REQUEST");
          break;
	  
        case E2AP_PDU_PR_successfulOutcome:
          break;
	  
        case E2AP_PDU_PR_unsuccessfulOutcome:
          break;
	  
        default:
          LOG_E("[E2AP] Invalid message index=%d in E2AP-PDU", index);
          break;
	}
      break;
      
    case ProcedureCode_id_RICcontrol: // 4
      switch(index)
	{
        case E2AP_PDU_PR_initiatingMessage: {
          LOG_I("[E2AP] Received RIC-CONTROL-REQUEST");
          e2ap_handle_RICControlRequest(pdu, socket_fd, e2sim);
        }
          break;

        case E2AP_PDU_PR_successfulOutcome:
          LOG_I("[E2AP] Received RIC-CONTROL-ACKNOWLEDGE");
          break;

        case E2AP_PDU_PR_unsuccessfulOutcome:
          LOG_I("[E2AP] Received RIC-CONTROL-FAILURE");
          break;

        default:
          LOG_E("[E2AP] Invalid message index=%d in E2AP-PDU", index);
          break;
	}
      break;

    case ProcedureCode_id_RICsubscription: //RIC SUBSCRIPTION = 201
      switch(index)
	{
        case E2AP_PDU_PR_initiatingMessage: { //initiatingMessage 
          LOG_I("[E2AP] Received RIC-SUBSCRIPTION-REQUEST");
	  //          e2ap_handle_RICSubscriptionRequest(pdu, socket_fd);
	  long func_id = encoding::get_function_id_from_subscription(pdu);
	  fprintf(stderr, "Function Id of message is %d\n", func_id);
	  SubscriptionCallback cb;

	  bool func_exists = true;

	  try {
	    cb = e2sim->get_subscription_callback(func_id);
	  } catch(const std::out_of_range& e) {
	    func_exists = false;
	  }

	  if (func_exists) {
	    fprintf(stderr, "Calling callback function\n");
	    cb(pdu);
	  } else {
	    fprintf(stderr, "Error: No RAN Function with this ID exists\n");
	  }
	  //	  callback_kpm_subscription_request(pdu, socket_fd);

	}
          break;
	  
        case E2AP_PDU_PR_successfulOutcome:
          LOG_I("[E2AP] Received RIC-SUBSCRIPTION-RESPONSE");
          break;
	  
        case E2AP_PDU_PR_unsuccessfulOutcome:
          LOG_I("[E2AP] Received RIC-SUBSCRIPTION-FAILURE");
          break;
	  
        default:
          LOG_E("[E2AP] Invalid message index=%d in E2AP-PDU", index);
          break;
	}
      break;

    case ProcedureCode_id_RICindication: // 205
      switch(index)
	{
        case E2AP_PDU_PR_initiatingMessage: //initiatingMessage
          LOG_I("[E2AP] Received RIC-INDICATION-REQUEST");
          // e2ap_handle_RICSubscriptionRequest(pdu, socket_fd);
          break;
        case E2AP_PDU_PR_successfulOutcome:
          LOG_I("[E2AP] Received RIC-INDICATION-RESPONSE");
          break;
	  
        case E2AP_PDU_PR_unsuccessfulOutcome:
          LOG_I("[E2AP] Received RIC-INDICATION-FAILURE");
          break;
	  
        default:
          LOG_E("[E2AP] Invalid message index=%d in E2AP-PDU %d", index,
                                    (int)ProcedureCode_id_RICindication);
          break;
	}
      break;

    case ProcedureCode_id_RICserviceQuery:
      switch (index)
        {
          case E2AP_PDU_PR_initiatingMessage:
          LOG_I("[E2AP] Received RIC-Service-Query")
          e2ap_handle_E2SeviceRequest(pdu, socket_fd, e2sim);
          break;

          default:
            LOG_E("[E2AP] Invalid message index=%d in E2AP-PDU %d", index,
                                    (int)ProcedureCode_id_RICserviceQuery);
          break;
        }
      break;

    case ProcedureCode_id_E2nodeConfigurationUpdate:
      switch (index)
        {
          case E2AP_PDU_PR_successfulOutcome:
          LOG_I("[E2AP] Received E2nodeConfigurationUpdate")
          break;

          default:
            LOG_E("[E2AP] Invalid message index=%d in E2AP-PDU %d", index,
                                    (int)ProcedureCode_id_E2nodeConfigurationUpdate);
          break;
        }
      break;

    case ProcedureCode_id_RICserviceUpdate:
      switch (index)
        {
          case E2AP_PDU_PR_successfulOutcome:
          LOG_I("[E2AP] Received RIC-SERVICE-UPDATE-SUCCESS")
          break;

          case E2AP_PDU_PR_unsuccessfulOutcome:
          LOG_I("[E2AP] Received RIC-SERVICE-UPDATE-FAILURE")
          break;

          default:
            LOG_E("[E2AP] Invalid message index=%d in E2AP-PDU %d", index,
                                    (int)ProcedureCode_id_RICserviceUpdate);
          break;
        }
      break;
    
    default:
      
      LOG_E("[E2AP] No available handler for procedureCode=%d", procedureCode);

      break;
    }
  ASN_STRUCT_FREE(asn_DEF_E2AP_PDU, pdu);
}

void e2ap_handle_E2SeviceRequest(E2AP_PDU_t* pdu, int &socket_fd, E2Sim *e2sim) {

  auto buffer_size = MAX_SCTP_BUFFER;
  unsigned char buffer[MAX_SCTP_BUFFER];
  E2AP_PDU_t* res_pdu = (E2AP_PDU_t*)calloc(1,sizeof(E2AP_PDU));

  // prepare ran function defination
  std::vector<encoding::ran_func_info> all_funcs;

  //Loop through RAN function definitions that are registered

  for (std::pair<long, OCTET_STRING_t*> elem : e2sim->getRegistered_ran_functions()) {
    printf("looping through ran func\n");
    encoding::ran_func_info next_func;

    next_func.ranFunctionId = elem.first;
    next_func.ranFunctionDesc = elem.second;
    next_func.ranFunctionRev = (long)3;
    all_funcs.push_back(next_func);
  }
    
  printf("about to call service update encode\n");

  encoding::generate_e2apv1_service_update(res_pdu, all_funcs);

  LOG_D("[E2AP] Created E2-SERVICE-UPDATE");

  e2ap_asn1c_print_pdu(res_pdu);

  sctp_buffer_t data;

  char error_buf[300] = {0, };
  size_t errlen = 0;

  asn_check_constraints(&asn_DEF_E2AP_PDU, res_pdu, error_buf, &errlen);
  printf("error length %d\n", errlen);
  printf("error buf %s\n", error_buf);

  auto er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, res_pdu, buffer, buffer_size);

  data.len = er.encoded;
  fprintf(stderr, "er encoded is %d\n", er.encoded);

  memcpy(data.buffer, buffer, er.encoded);

  //send response data over sctp
  if(sctp_send_data(socket_fd, data) > 0) {
    LOG_I("[SCTP] Sent E2-SERVICE-UPDATE");
  } else {
    LOG_E("[SCTP] Unable to send E2-SERVICE-UPDATE to peer");
  }
}

// Dispatches a RIC-CONTROL-REQUEST to whatever RAN Function registered a
// callback via register_sm_callback() for its RANfunctionID. The callback
// is responsible for decoding the E2SM-specific control header/message and
// sending back its own RIC-CONTROL-ACKNOWLEDGE/FAILURE (same self-contained
// pattern already used by the RIC SUBSCRIPTION callback, see
// E2AgentApp::onSubscriptionRequest) -- SmCallback has no return value, so
// there is no other way for it to report success/failure through this call.
// If no RAN Function is registered for that ID, this function sends the
// FAILURE itself (nothing else can).
void e2ap_handle_RICControlRequest(E2AP_PDU_t* pdu, int &socket_fd, E2Sim *e2sim) {

  RICcontrolRequest_t orig_req = pdu->choice.initiatingMessage->value.choice.RICcontrolRequest;

  int count = orig_req.protocolIEs.list.count;
  RICcontrolRequest_IEs_t **ies = (RICcontrolRequest_IEs_t**)orig_req.protocolIEs.list.array;

  long reqRequestorId = 0, reqInstanceId = 0, funcId = -1;

  for (int i = 0; i < count; i++) {
    RICcontrolRequest_IEs_t *next_ie = ies[i];
    switch (next_ie->value.present) {
      case RICcontrolRequest_IEs__value_PR_RICrequestID:
        reqRequestorId = next_ie->value.choice.RICrequestID.ricRequestorID;
        reqInstanceId = next_ie->value.choice.RICrequestID.ricInstanceID;
        break;
      case RICcontrolRequest_IEs__value_PR_RANfunctionID:
        funcId = next_ie->value.choice.RANfunctionID;
        break;
      default:
        break;
    }
  }

  SmCallback cb;
  bool func_exists = true;
  try {
    cb = e2sim->get_sm_callback(funcId);
  } catch (const std::out_of_range &e) {
    func_exists = false;
  }

  if (func_exists) {
    LOG_D("[E2AP] Dispatching RIC-CONTROL-REQUEST to sm_callback for funcId=%ld", funcId);
    cb(pdu);
  } else if (funcId < 0) {
    // funcId stayed at its -1 sentinel: the request decoded (rval.code ==
    // RC_OK, checked upstream in e2ap_handle_sctp_data) but genuinely had no
    // RANfunctionID IE. RANfunctionID_t's ASN.1 range excludes negative
    // values, so encoding a FAILURE response with this placeholder would hit
    // the exact "Unable to aper encode" crash already fixed once for the
    // RIC SUBSCRIPTION reject-path (see doc/fixes/2026-08-24 in Simu5G) --
    // there's no well-formed RANfunctionID to answer with, so drop silently
    // instead of responding with a fabricated one.
    LOG_E("[E2AP] RIC-CONTROL-REQUEST has no RANfunctionID IE -- dropping, can't respond meaningfully");
  } else {
    LOG_E("[E2AP] No RAN Function with ID %ld registered for RIC CONTROL", funcId);
    E2AP_PDU_t *fail_pdu = (E2AP_PDU_t*)calloc(1, sizeof(E2AP_PDU_t));
    encoding::generate_e2apv1_control_failure(fail_pdu, reqRequestorId, reqInstanceId, funcId,
                                               CauseRICrequest_ran_function_id_invalid);
    e2sim->encode_and_send_sctp_data(fail_pdu);
  }
}

void e2ap_send_e2nodeConfigUpdate(int &socket_fd) {

  auto buffer_size = MAX_SCTP_BUFFER;
  unsigned char buffer[MAX_SCTP_BUFFER];
  E2AP_PDU_t* pdu = (E2AP_PDU_t*)calloc(1,sizeof(E2AP_PDU));

  LOG_D("about to call e2nodeconfigUpdate encode\n");

  encoding::generate_e2apv2_config_update(pdu);

  LOG_D("[E2AP] Created E2nodeConfigUpdate");

  e2ap_asn1c_print_pdu(pdu);

  sctp_buffer_t data;

  char error_buf[300] = {0, };
  size_t errlen = 0;

  asn_check_constraints(&asn_DEF_E2AP_PDU, pdu, error_buf, &errlen);

  auto er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu, buffer, buffer_size);

  data.len = er.encoded;
  fprintf(stderr, "er encoded is %d\n", er.encoded);

  memcpy(data.buffer, buffer, er.encoded);

  //send response data over sctp
  if(sctp_send_data(socket_fd, data) > 0) {
    LOG_I("[SCTP] Sent E2nodeConfigUpdate");
  } else {
    LOG_E("[SCTP] Unable to send E2nodeConfigUpdate to peer");
  }
}

void e2ap_handle_E2SetupRequest(E2AP_PDU_t* pdu, int &socket_fd) {

  
  E2AP_PDU_t* res_pdu = (E2AP_PDU_t*)calloc(1, sizeof(E2AP_PDU));
  encoding::generate_e2apv1_setup_response(res_pdu);

  
  LOG_D("[E2AP] Created E2-SETUP-RESPONSE");

  e2ap_asn1c_print_pdu(res_pdu);


  auto buffer_size = MAX_SCTP_BUFFER;
  unsigned char buffer[MAX_SCTP_BUFFER];
  
  sctp_buffer_t data;
  auto er = asn_encode_to_buffer(nullptr, ATS_BASIC_XER, &asn_DEF_E2AP_PDU, res_pdu, buffer, buffer_size);

  data.len = er.encoded;
  fprintf(stderr, "er encoded is %d\n", er.encoded);  
  
  //data.len = e2ap_asn1c_encode_pdu(res_pdu, &buf);
  memcpy(data.buffer, buffer, er.encoded);

  //send response data over sctp
  if(sctp_send_data(socket_fd, data) > 0) {
    LOG_I("[SCTP] Sent E2-SETUP-RESPONSE");
  } else {
    LOG_E("[SCTP] Unable to send E2-SETUP-RESPONSE to peer");
  }

  sleep(5);

  //Sending Subscription Request

  E2AP_PDU_t* pdu_sub = (E2AP_PDU_t*)calloc(1,sizeof(E2AP_PDU));

  encoding::generate_e2apv1_subscription_request(pdu_sub);

  xer_fprint(stderr, &asn_DEF_E2AP_PDU, pdu_sub);

  auto buffer_size2 = MAX_SCTP_BUFFER;
  unsigned char buffer2[MAX_SCTP_BUFFER];
  
  sctp_buffer_t data2;

  auto er2 = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu_sub, buffer2, buffer_size2);
  
  data2.len = er2.encoded;
  memcpy(data2.buffer, buffer2, er2.encoded);
  
  fprintf(stderr, "er encded is %d\n", er2.encoded);

  if(sctp_send_data(socket_fd, data2) > 0) {
    LOG_I("[SCTP] Sent E2-SUBSCRIPTION-REQUEST");
  } else {
    LOG_E("[SCTP] Unable to send E2-SUBSCRIPTION-REQUEST to peer");
  }  


}

/*
void e2ap_handle_RICSubscriptionRequest(E2AP_PDU_t* pdu, int &socket_fd)
{

  //Send back Subscription Success Response

  E2AP_PDU_t* pdu_resp = (E2AP_PDU_t*)calloc(1,sizeof(E2AP_PDU));

  generate_e2apv1_subscription_response(pdu_resp, pdu);

  fprintf(stderr, "Subscription Response\n");

  xer_fprint(stderr, &asn_DEF_E2AP_PDU, pdu_resp);

  auto buffer_size2 = MAX_SCTP_BUFFER;
  unsigned char buffer2[MAX_SCTP_BUFFER];
  
  sctp_buffer_t data2;

  auto er2 = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu_resp, buffer2, buffer_size2);
  data2.len = er2.encoded;

  fprintf(stderr, "er encded is %d\n", er2.encoded);

  memcpy(data2.buffer, buffer2, er2.encoded);

  if(sctp_send_data(socket_fd, data2) > 0) {
    LOG_I("[SCTP] Sent RIC-SUBSCRIPTION-RESPONSE");
  } else {
    LOG_E("[SCTP] Unable to send RIC-SUBSCRIPTION-RESPONSE to peer");
  }
  
  
  //Send back an Indication

  E2AP_PDU_t* pdu_ind = (E2AP_PDU_t*)calloc(1,sizeof(E2AP_PDU));

  generate_e2apv1_indication_request(pdu_ind);

  xer_fprint(stderr, &asn_DEF_E2AP_PDU, pdu_ind);

  auto buffer_size = MAX_SCTP_BUFFER;
  unsigned char buffer[MAX_SCTP_BUFFER];
  
  sctp_buffer_t data;

  auto er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu_ind, buffer, buffer_size);
  data.len = er.encoded;

  fprintf(stderr, "er encded is %d\n", er.encoded);

  memcpy(data.buffer, buffer, er.encoded);

  if(sctp_send_data(socket_fd, data) > 0) {
    LOG_I("[SCTP] Sent RIC-INDICATION-REQUEST");
  } else {
    LOG_E("[SCTP] Unable to send RIC-INDICATION-REQUEST to peer");
  }  

}
*/



