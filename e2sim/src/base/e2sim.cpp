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

#include <stdio.h>
#include <unistd.h>
#include <string>
#include <iostream>
#include <fstream>
#include <vector>

#include "e2sim.hpp"
#include "e2sim_defs.h"
#include "e2sim_sctp.hpp"
#include "e2ap_message_handler.hpp"
#include "encode_e2apv1.hpp"
#include "RANfunctionOID.h"

using namespace std;

std::unordered_map<long, OCTET_STRING_t*> E2Sim::getRegistered_ran_functions() {
  return ran_functions_registered;
}

void E2Sim::register_subscription_callback(long func_id, SubscriptionCallback cb) {
  fprintf(stderr,"%%%%about to register callback for subscription for func_id %ld\n", func_id);
  subscription_callbacks[func_id] = cb;

}

SubscriptionCallback E2Sim::get_subscription_callback(long func_id) {
  fprintf(stderr, "%%%%we are getting the subscription callback for func id %ld\n", func_id);
  SubscriptionCallback cb;

  try {
    cb = subscription_callbacks.at(func_id);
  } catch(const std::out_of_range& e) {
    throw std::out_of_range("Function ID is not registered");
  }
  return cb;

}

void E2Sim::register_sm_callback(long func_id, SmCallback cb) {
  fprintf(stderr, "%%%%about to register callback for e2sm for func_id %ld\n", func_id);
  sm_callbacks[func_id] = cb;
}

SmCallback E2Sim::get_sm_callback(long func_id) {
  fprintf(stderr, "%%%%we are getting the e2sm callback for func id %ld\n", func_id);
  SmCallback cb;

  try {
    cb = sm_callbacks.at(func_id);
  } catch(const std::out_of_range& e) {
    throw std::out_of_range("Function ID is not registered");
  }
  return cb;
}

void E2Sim::register_e2sm(long func_id, OCTET_STRING_t *ostr) {

  //Error conditions:
  //If we already have an entry for func_id
  
  printf("%%%%about to register e2sm func desc for %d\n", func_id);

  ran_functions_registered[func_id] = ostr;

}


void E2Sim::encode_and_send_sctp_data(E2AP_PDU_t* pdu)
{
  uint8_t       *buf;
  sctp_buffer_t data;

  data.len = e2ap_asn1c_encode_pdu(pdu, &buf);
  memcpy(data.buffer, buf, min(data.len, MAX_SCTP_BUFFER));
  if (buf) free(buf);

  sctp_send_data(client_fd, data);
}


void E2Sim::wait_for_sctp_data()
{
  sctp_buffer_t recv_buf;
  if(sctp_receive_data(client_fd, recv_buf) > 0)
  {
    LOG_I("[SCTP] Received new data of size %d", recv_buf.len);
    e2ap_handle_sctp_data(client_fd, recv_buf, false, this);
  }
}



void E2Sim::generate_e2apv1_subscription_response_success(E2AP_PDU *e2ap_pdu, long reqActionIdsAccepted[], long reqActionIdsRejected[], int accept_size, int reject_size, long reqRequestorId, long reqInstanceId) {
  encoding::generate_e2apv1_subscription_response_success(e2ap_pdu, reqActionIdsAccepted, reqActionIdsRejected, accept_size, reject_size, reqRequestorId, reqInstanceId);
}

void E2Sim::generate_e2apv1_indication_request_parameterized(E2AP_PDU *e2ap_pdu, long requestorId, long instanceId, long ranFunctionId, long actionId, long seqNum, uint8_t *ind_header_buf, int header_length, uint8_t *ind_message_buf, int message_length) {
  encoding::generate_e2apv1_indication_request_parameterized(e2ap_pdu, requestorId, instanceId, ranFunctionId, actionId, seqNum, ind_header_buf, header_length, ind_message_buf, message_length);

}

int E2Sim::connect_and_setup(std::string server_ip, uint16_t server_port, uint16_t local_port, std::string gnb_id, std::string plmn_id) {
  LOG_I("Start E2 Agent (E2 Simulator)");

  client_fd = sctp_start_client(server_ip.c_str(), server_port, local_port);
  if (client_fd < 0) {
    return client_fd;
  }

  auto *pdu_setup = (E2AP_PDU_t *) calloc(1, sizeof(E2AP_PDU));

  std::vector<encoding::ran_func_info> all_funcs;

  // RANfunctionOID is mandatory in the E2AP v02.00 RANfunction-Item but
  // nothing upstream of connect_and_setup() (register_e2sm() included)
  // carries a real one yet, so this uses the same placeholder value as
  // run_loop() above. TODO: thread a real per-function OID through once
  // callers need it (e.g. an overload of register_e2sm()).
  auto *ranFunctionOIDe = (RANfunctionOID_t*)calloc(1, sizeof(RANfunctionOID_t));
  uint8_t *oidBuf = (uint8_t*)"OID123";
  ranFunctionOIDe->buf = (uint8_t*)calloc(1, strlen((char*)oidBuf) + 1);
  memcpy(ranFunctionOIDe->buf, oidBuf, strlen((char*)oidBuf) + 1);
  ranFunctionOIDe->size = strlen((char*)oidBuf);

  // Loop through RAN function definitions that are registered
  for (std::pair<long, OCTET_STRING_t*> elem : ran_functions_registered) {
    encoding::ran_func_info next_func;
    next_func.ranFunctionId = elem.first;
    next_func.ranFunctionDesc = elem.second;
    next_func.ranFunctionRev = (long)2;
    next_func.ranFunctionOId = ranFunctionOIDe;
    all_funcs.push_back(next_func);
  }

  generate_e2apv1_setup_request_parameterized(pdu_setup, all_funcs, (uint8_t *) gnb_id.c_str(), (uint8_t *) plmn_id.c_str());

  xer_fprint(stderr, &asn_DEF_E2AP_PDU, pdu_setup);

  sctp_buffer_t data_buf;
  memset(data_buf.buffer, 0, MAX_SCTP_BUFFER);
  data_buf.len = 0;

  char error_buf[300] = {0, };
  size_t errlen = 0;
  asn_check_constraints(&asn_DEF_E2AP_PDU, pdu_setup, error_buf, &errlen);

  auto er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu_setup, data_buf.buffer, MAX_SCTP_BUFFER);
  data_buf.len = er.encoded;

  if (sctp_send_data(client_fd, data_buf) > 0) {
    LOG_I("[SCTP] Sent E2-SETUP-REQUEST");
  } else {
    LOG_E("[SCTP] Unable to send E2-SETUP-REQUEST to peer");
  }

  return client_fd;
}

int E2Sim::get_client_fd() const {
  return client_fd;
}

bool E2Sim::receive_and_dispatch() {
  sctp_buffer_t data_buf;
  memset(data_buf.buffer, 0, MAX_SCTP_BUFFER);
  data_buf.len = 0;

  if (sctp_receive_data(client_fd, data_buf) <= 0)
    return false;

  LOG_D("[SCTP] Received new data of size %d", data_buf.len);
  e2ap_handle_sctp_data(client_fd, data_buf, false, this);
  return true;
}

int E2Sim::run_loop(int argc, char* argv[]){

  printf("Start E2 Agent (E2 Simulator\n");

  ifstream simfile;
  string line;

  simfile.open("simulation.txt", ios::in);

  if (simfile.is_open()) {

    while (getline(simfile, line)) {
      cout << line << "\n";
    }

    simfile.close();

  }

  bool xmlenc = false;

  options_t ops = read_input_options(argc, argv);

  printf("After reading input options\n");

  //E2 Agent will automatically restart upon sctp disconnection
  //  int server_fd = sctp_start_server(ops.server_ip, ops.server_port);

  client_fd = sctp_start_client(ops.server_ip, ops.server_port);
  E2AP_PDU_t* pdu_setup = (E2AP_PDU_t*)calloc(1,sizeof(E2AP_PDU));

  printf("After starting client\n");
  printf("client_fd value is %d\n", client_fd);
  
  std::vector<encoding::ran_func_info> all_funcs;
  RANfunctionOID_t *ranFunctionOIDe = (RANfunctionOID_t*)calloc(1,sizeof(RANfunctionOID_t));
  uint8_t *buf = (uint8_t*)"OID123";
  ranFunctionOIDe->buf = (uint8_t*)calloc(1,strlen((char*)buf)+1);
  memcpy(ranFunctionOIDe->buf, buf, strlen((char*)buf)+1);
  ranFunctionOIDe->size = strlen((char*)buf);

  //Loop through RAN function definitions that are registered

  for (std::pair<long, OCTET_STRING_t*> elem : ran_functions_registered) {
    printf("looping through ran func\n");
    encoding::ran_func_info next_func;

    next_func.ranFunctionId = elem.first;
    next_func.ranFunctionDesc = elem.second;
    next_func.ranFunctionRev = (long)2;
    next_func.ranFunctionOId = ranFunctionOIDe;

    all_funcs.push_back(next_func);
  }
    
  printf("about to call setup request encode\n");
  // Placeholder gnb_id/plmn_id: this blocking run_loop(argc, argv) entry point
  // has no CLI-supplied gnb_id/plmn_id (options_t doesn't carry them), so it
  // keeps using the same fixed values the encoder used to hardcode internally.
  uint8_t placeholder_gnb_id[4] = {0xB5, 0xC6, 0x77, 0x88};
  uint8_t placeholder_plmn_id[3] = {'7', '4', '7'};
  generate_e2apv1_setup_request_parameterized(pdu_setup, all_funcs, placeholder_gnb_id, placeholder_plmn_id);

  printf("After generating e2setup req\n");

  xer_fprint(stderr, &asn_DEF_E2AP_PDU, pdu_setup);

  printf("After XER Encoding\n");

  auto buffer_size = MAX_SCTP_BUFFER;
  unsigned char buffer[MAX_SCTP_BUFFER];
  
  sctp_buffer_t data;

  char error_buf[300] = {0, };
  size_t errlen = 0;

  asn_check_constraints(&asn_DEF_E2AP_PDU, pdu_setup, error_buf, &errlen);
  printf("error length %d\n", errlen);
  printf("error buf %s\n", error_buf);

  auto er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu_setup, buffer, buffer_size);

  data.len = er.encoded;

  fprintf(stderr, "er encded is %d\n", er.encoded);

  memcpy(data.buffer, buffer, er.encoded);

  if(sctp_send_data(client_fd, data) > 0) {
    LOG_I("[SCTP] Sent E2-SETUP-REQUEST");
  } else {
    LOG_E("[SCTP] Unable to send E2-SETUP-REQUEST to peer");
  }

  buffer_size = MAX_SCTP_BUFFER;
  memset(buffer, '\0', sizeof(buffer));
  E2AP_PDU_t* pdu = (E2AP_PDU_t*)calloc(1,sizeof(E2AP_PDU));

  LOG_D("about to call E2ResetRequest encode\n");

  encoding::generate_e2apv2_reset_request(pdu);

  LOG_D("[E2AP] Created E2ResetRequest");

  e2ap_asn1c_print_pdu(pdu);

  sctp_buffer_t resetdata;

  error_buf[300] = {0, };
   errlen = 0;

  asn_check_constraints(&asn_DEF_E2AP_PDU, pdu, error_buf, &errlen);
  printf("error length %d\n", errlen);
  printf("error buf %s\n", error_buf);
  er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, &asn_DEF_E2AP_PDU, pdu, buffer, buffer_size);

  resetdata.len = er.encoded;
  fprintf(stderr, "er encoded is %d\n", er.encoded);

  memcpy(resetdata.buffer, buffer, er.encoded);

  //send response data over sctp
  if(sctp_send_data(client_fd, resetdata) > 0) {
    LOG_I("[SCTP] Sent E2ResetRequest");
  } else {
    LOG_E("[SCTP] Unable to send E2ResetRequest to RIC");
  }


  sctp_buffer_t recv_buf;

  LOG_I("[SCTP] Waiting for SCTP data");

  while(1) //constantly looking for data on SCTP interface
  {
    if(sctp_receive_data(client_fd, recv_buf) <= 0)
      break;

    LOG_I("[SCTP] Received new data of size %d", recv_buf.len);

    e2ap_handle_sctp_data(client_fd, recv_buf, xmlenc, this);
    if (xmlenc) xmlenc = false;
  }

  return 0;
}
