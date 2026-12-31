// Standalone validation harness: exercises the exact same e2sim + kpm_bridge
// code path as Simu5G's E2AgentApp (connect_and_setup, register_e2sm,
// register_subscription_callback, receive_and_dispatch,
// generate_e2apv1_indication_request_parameterized) against a real Near-RT
// RIC, without any OMNeT++ scaffolding. Used to isolate e2sim/network issues
// from Simu5G integration issues before running the full simulation.
//
// Updated for the E2SM-KPM v4.00 bridge: Style 1 (cell PRB usage) and
// Style 2 (per-UE non-GBR delay/PDR, subscribed via ActionDefinition-
// Format2 whose ueID.gNB-UEID.cell-RNTI.c-RNTI carries a fake MacNodeId --
// see kpm_bridge.h for the convention). Style 5 no longer exists (it was
// never wired up in E2AgentApp and depended on the retired v01.02 CU-UP
// container encoding).

#include <e2sim.hpp>
#include <encode_e2apv1.hpp>
#include <kpm_bridge.h>

extern "C" {
#include "InitiatingMessage.h"
#include "ProtocolIE-Field.h"
#include "ProtocolIE-SingleContainer.h"
#include "RICsubscriptionRequest.h"
#include "RICsubscriptionDetails.h"
#include "RICactions-ToBeSetup-List.h"
#include "RICaction-ToBeSetup-Item.h"
#include "RICactionType.h"
#include "RICrequestID.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include <sys/select.h>
#include <unistd.h>
#include <ctime>

static constexpr long kRanFunctionId = 2;

struct Subscription {
    long ricActionId;
    int style;          // 1 = cell PRB usage, 2 = per-UE non-GBR delay/PDR
    long macNodeId;      // only meaningful for style == 2
};

static E2Sim e2sim;
static std::vector<Subscription> subscriptions;
static long ricRequestorId = 0, ricInstanceId = 0;
static long seqNum = 1;
static uint8_t gnbIdBytes[4] = {0x00, 0x00, 0x00, 0x01};
static uint8_t plmnIdBytes[3]; // filled by encodePlmnBcd("00101")

static std::vector<uint8_t> encodePlmnBcd(const std::string &mccMnc) {
    auto digit = [&](size_t i) -> uint8_t { return (uint8_t)(mccMnc[i] - '0'); };
    uint8_t mcc1 = digit(0), mcc2 = digit(1), mcc3 = digit(2);
    uint8_t mnc1 = digit(3), mnc2 = digit(4);
    uint8_t mnc3 = (mccMnc.size() == 6) ? digit(5) : 0xF;
    return { (uint8_t)((mcc2 << 4) | mcc1), (uint8_t)((mnc3 << 4) | mcc3), (uint8_t)((mnc2 << 4) | mnc1) };
}

static void sendIndication(long ricActionId, uint8_t *msgBuf, long msgLen, const char *label) {
    uint8_t *hdrBuf = nullptr;
    long hdrLen = kpm_bridge_indication_header("SIMU5G-standalone-test", &hdrBuf);
    if (hdrLen < 0 || msgLen < 0) {
        printf("[test] %s encode FAILED: hdrLen=%ld msgLen=%ld\n", label, hdrLen, msgLen);
        free(hdrBuf);
        free(msgBuf);
        return;
    }

    auto *pdu = (E2AP_PDU *)calloc(1, sizeof(E2AP_PDU));
    e2sim.generate_e2apv1_indication_request_parameterized(pdu, ricRequestorId, ricInstanceId, kRanFunctionId,
                                                             ricActionId, seqNum++, hdrBuf, (int)hdrLen, msgBuf,
                                                             (int)msgLen);
    e2sim.encode_and_send_sctp_data(pdu);
    printf("[test] Sent %s RIC Indication (actionId=%ld seqNum=%ld)\n", label, ricActionId, seqNum - 1);
    free(hdrBuf);
    free(msgBuf);
}

static void sendStyle1(long ricActionId) {
    uint8_t *msgBuf = nullptr;
    long msgLen = kpm_bridge_style1_message(37, 21, &msgBuf);
    sendIndication(ricActionId, msgBuf, msgLen, "Style1");
}

static void sendStyle2(long ricActionId, long macNodeId) {
    // Fixed test values -- delay in ms, PDR in ppm (matches
    // UeStatsCollector's units, see encode_kpm.hpp).
    uint8_t *msgBuf = nullptr;
    long msgLen = kpm_bridge_style2_message(12, 8, 500, 300, &msgBuf);
    printf("[test] Style2 for MacNodeId=%ld\n", macNodeId);
    sendIndication(ricActionId, msgBuf, msgLen, "Style2");
}

static void onSubscriptionRequest(E2AP_PDU_t *sub_req_pdu) {
    printf("[test] Received RIC Subscription Request\n");

    RICsubscriptionRequest_t orig_req =
            sub_req_pdu->choice.initiatingMessage->value.choice.RICsubscriptionRequest;

    int count = orig_req.protocolIEs.list.count;
    auto **ies = (RICsubscriptionRequest_IEs_t **)orig_req.protocolIEs.list.array;

    std::vector<long> actionIdsAccept, actionIdsReject;

    for (int i = 0; i < count; i++) {
        RICsubscriptionRequest_IEs_t *next_ie = ies[i];
        switch (next_ie->value.present) {
            case RICsubscriptionRequest_IEs__value_PR_RICrequestID: {
                RICrequestID_t reqId = next_ie->value.choice.RICrequestID;
                ricRequestorId = reqId.ricRequestorID;
                ricInstanceId = reqId.ricInstanceID;
                break;
            }
            case RICsubscriptionRequest_IEs__value_PR_RICsubscriptionDetails: {
                RICsubscriptionDetails_t subDetails = next_ie->value.choice.RICsubscriptionDetails;
                RICactions_ToBeSetup_List_t actionList = subDetails.ricAction_ToBeSetup_List;
                int actionCount = actionList.list.count;
                auto **item_array = actionList.list.array;
                for (int a = 0; a < actionCount; a++) {
                    auto *item = (RICaction_ToBeSetup_ItemIEs *)item_array[a];
                    RICactionID_t actionId = item->value.choice.RICaction_ToBeSetup_Item.ricActionID;
                    RICactionType_t actionType = item->value.choice.RICaction_ToBeSetup_Item.ricActionType;
                    RICactionDefinition_t *actionDef =
                        item->value.choice.RICaction_ToBeSetup_Item.ricActionDefinition;

                    if (actionType != RICactionType_report || actionDef == nullptr) {
                        printf("[test] actionId=%ld: actionType=%ld actionDef=%p -- rejecting\n",
                               (long)actionId, (long)actionType, (void *)actionDef);
                        actionIdsReject.push_back(actionId);
                        continue;
                    }

                    long macNodeId = 0;
                    int style = kpm_bridge_decode_action_definition(actionDef->buf, (long)actionDef->size,
                                                                      &macNodeId);
                    if (style == 0) {
                        printf("[test] actionId=%ld: could not decode/unsupported ActionDefinition, rejecting\n",
                               (long)actionId);
                        actionIdsReject.push_back(actionId);
                        continue;
                    }

                    subscriptions.push_back({(long)actionId, style, macNodeId});
                    actionIdsAccept.push_back(actionId);
                    printf("[test] actionId=%ld accepted: style=%d macNodeId=%ld\n", (long)actionId, style,
                           macNodeId);
                }
                break;
            }
            default: break;
        }
    }

    printf("[test] requestorId=%ld instanceId=%ld accept=%zu reject=%zu\n",
           ricRequestorId, ricInstanceId, actionIdsAccept.size(), actionIdsReject.size());

    auto *resp_pdu = (E2AP_PDU *)calloc(1, sizeof(E2AP_PDU));
    e2sim.generate_e2apv1_subscription_response_success(
            resp_pdu, actionIdsAccept.empty() ? nullptr : actionIdsAccept.data(),
            actionIdsReject.empty() ? nullptr : actionIdsReject.data(), (int)actionIdsAccept.size(),
            (int)actionIdsReject.size(), ricRequestorId, ricInstanceId);
    e2sim.encode_and_send_sctp_data(resp_pdu);
    printf("[test] Sent RIC Subscription Response (success)\n");
}

int main() {
    auto plmnVec = encodePlmnBcd("00101");
    memcpy(plmnIdBytes, plmnVec.data(), 3);

    uint8_t *rfdBuf = nullptr;
    long rfdLen = kpm_bridge_ran_function_description(&rfdBuf);
    printf("[test] RAN Function Description encoded: %ld bytes\n", rfdLen);
    if (rfdLen < 0) { fprintf(stderr, "[test] FAILED to encode RAN Function Description\n"); return 1; }

    auto *rfdOstr = (OCTET_STRING_t *)calloc(1, sizeof(OCTET_STRING_t));
    rfdOstr->buf = rfdBuf;
    rfdOstr->size = (size_t)rfdLen;
    e2sim.register_e2sm(kRanFunctionId, rfdOstr);
    e2sim.register_subscription_callback(kRanFunctionId, &onSubscriptionRequest);

    std::string gnbIdRaw((const char *)gnbIdBytes, 4);
    std::string plmnIdRaw((const char *)plmnIdBytes, 3);

    int fd = e2sim.connect_and_setup("127.0.0.1", 36421, 36422, gnbIdRaw, plmnIdRaw);
    printf("[test] connect_and_setup returned fd=%d\n", fd);
    if (fd < 0) { fprintf(stderr, "[test] FAILED to connect to RIC\n"); return 1; }

    time_t lastIndication = 0;
    for (int iter = 0; iter < 1200; iter++) { // ~120s at 100ms poll
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv{0, 100000}; // 100ms
        int ret = select(fd + 1, &rfds, nullptr, nullptr, &tv);
        if (ret > 0 && FD_ISSET(fd, &rfds)) {
            if (!e2sim.receive_and_dispatch()) {
                printf("[test] Connection closed by peer\n");
                break;
            }
        }
        if (!subscriptions.empty()) {
            time_t now = time(nullptr);
            if (now != lastIndication) {
                for (const auto &sub : subscriptions) {
                    if (sub.style == 1) sendStyle1(sub.ricActionId);
                    else if (sub.style == 2) sendStyle2(sub.ricActionId, sub.macNodeId);
                }
                lastIndication = now;
            }
        }
    }

    printf("[test] Done.\n");
    return 0;
}
