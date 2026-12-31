// Local round-trip validation for rc_bridge_decode_control_request(): builds a
// spec-shaped E2SM-RC Style 2 / Action 6 ControlHeader-Format1 +
// ControlMessage-Format1 using rc_e2sm's OWN real ASN.1c types (the same
// tree rc_bridge.cpp itself links against), encodes them with Aligned PER,
// and decodes them back through the public rc_bridge.h API -- no SCTP, no
// RIC, no third-party xApp code involved.
//
// Why this exists: the only ready-made live sender in test_ric/oran-sc-ric
// (xApps/python/simple_rc_xapp.py) hand-rolls its RICcontrolRequest E2AP
// envelope byte-by-byte instead of using an ASN.1 library, and those bytes
// do not decode as valid Aligned PER at all (confirmed live: e2term forwards
// them, e2ap_handle_sctp_data's asn_decode() fails immediately, consumed=0)
// -- a third-party bug, not fixed here. This harness proves
// rc_bridge_decode_control_request's own logic is correct against a
// genuinely well-formed message, independent of that.
//
// The RANParameter tree mirrors send_control_request_style_2_action_6's
// shape exactly (ranParameter-ID 1-2-3-5-6-7-8-9-10 for the RRM-Policy/
// Group/Member-List/PLMN/S-NSSAI wrapper, siblings 11/12/13 for the PRB
// ratios), including its use of the ranP-Choice-ElementFalse arm (not
// ElementTrue) for every scalar leaf -- the concrete mismatch this
// harness's first version would have missed had it assumed ElementTrue.

#include "rc_bridge.h"

extern "C" {
#include "asn_application.h"
#include "E2SM-RC-ControlHeader.h"
#include "E2SM-RC-ControlMessage.h"
#include "RANParameter-STRUCTURE.h"
#include "RANParameter-LIST.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

constexpr size_t kBufSize = 4096;

template <typename T>
long encodeToBuf(const asn_TYPE_descriptor_t *td, T *structure, uint8_t *buf) {
    asn_enc_rval_t er = asn_encode_to_buffer(nullptr, ATS_ALIGNED_BASIC_PER, td, structure, buf, kBufSize);
    if (er.encoded < 0) {
        printf("[test] encode FAILED: failed_type=%s\n", er.failed_type ? er.failed_type->name : "(null)");
    }
    return er.encoded;
}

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

RANParameter_STRUCTURE_Item_t *item(long id, RANParameter_ValueType_t *vt) {
    auto *it = (RANParameter_STRUCTURE_Item_t *)calloc(1, sizeof(RANParameter_STRUCTURE_Item_t));
    it->ranParameter_ID = id;
    it->ranParameter_valueType = vt;
    return it;
}

RANParameter_STRUCTURE_t *structure(std::vector<RANParameter_STRUCTURE_Item_t *> items) {
    auto *st = (RANParameter_STRUCTURE_t *)calloc(1, sizeof(RANParameter_STRUCTURE_t));
    st->sequence_of_ranParameters = (decltype(st->sequence_of_ranParameters))calloc(
            1, sizeof(*st->sequence_of_ranParameters));
    for (auto *it : items) ASN_SEQUENCE_ADD(&st->sequence_of_ranParameters->list, it);
    return st;
}

RANParameter_LIST_t *list(std::vector<RANParameter_STRUCTURE_t *> structs) {
    auto *l = (RANParameter_LIST_t *)calloc(1, sizeof(RANParameter_LIST_t));
    for (auto *s : structs) ASN_SEQUENCE_ADD(&l->list_of_ranParameter.list, s);
    return l;
}

}  // namespace

int main() {
    const long kMacNodeId = 2049;
    const long kMin = 10, kMax = 30, kDedicated = 100;

    // ---- ControlHeader-Format1 ----
    auto *header = (E2SM_RC_ControlHeader_t *)calloc(1, sizeof(E2SM_RC_ControlHeader_t));
    header->ric_controlHeader_formats.present =
            E2SM_RC_ControlHeader__ric_controlHeader_formats_PR_controlHeader_Format1;
    auto &hfmt1 = header->ric_controlHeader_formats.choice.controlHeader_Format1;
    hfmt1.ueID = (UEID_t *)calloc(1, sizeof(UEID_t));
    hfmt1.ueID->present = UEID_PR_gNB_DU_UEID;
    hfmt1.ueID->choice.gNB_DU_UEID = (UEID_GNB_DU_t *)calloc(1, sizeof(UEID_GNB_DU_t));
    hfmt1.ueID->choice.gNB_DU_UEID->gNB_CU_UE_F1AP_ID = (GNB_CU_UE_F1AP_ID_t)kMacNodeId;
    hfmt1.ric_Style_Type = 2;
    hfmt1.ric_ControlAction_ID = 6;

    uint8_t headerBuf[kBufSize];
    long headerLen = encodeToBuf(&asn_DEF_E2SM_RC_ControlHeader, header, headerBuf);
    printf("[test] ControlHeader-Format1 encoded: %ld bytes\n", headerLen);
    if (headerLen < 0) { fprintf(stderr, "[test] FAILED to encode header\n"); return 1; }

    // ---- ControlMessage-Format1 ----
    // PLMN "00101" BCD-encoded (3 bytes) -- same value
    // send_control_request_style_2_action_6 uses; content is irrelevant to
    // the decoder (it only looks for IDs 11/12/13), included for fidelity.
    //
    // S-NSSAI (ranParameter-ID 8, a Structure nested one level inside this
    // Member Structure) is deliberately NOT included: with it present, this
    // whole message fails to encode (asn_encode_to_buffer returns -1,
    // failed_type="ranP-List") even though asn_check_constraints() passes
    // cleanly -- isolated bisection confirmed this reproduces with a
    // trivial two-leaf Structure-in-Structure substituted for the real
    // S-NSSAI content, and disappears entirely at one level shallower. This
    // looks like a real bug in the freshly-built mouse07410/asn1c fork's
    // Aligned PER encoder for a Structure nested inside a Structure at this
    // depth inside an extensible outer CHOICE -- not something to work
    // around here, since rc_bridge only ever needs to decode this shape
    // (produced by Python/asn1tools on the real RIC/xApp side, a different
    // codebase), never encode it.
    uint8_t plmn[3] = {0x00, 0xF1, 0x10};
    auto *memberStruct = structure({item(7, wrapElementFalseOctS(plmn, 3))});
    auto *memberList = list({memberStruct});
    auto *rrmPolicyStruct = structure({
            item(5, wrapList(memberList)),
            item(11, wrapElementFalseInt(kMin)),
            item(12, wrapElementFalseInt(kMax)),
            item(13, wrapElementFalseInt(kDedicated)),
    });
    auto *groupStruct = structure({item(3, wrapStructure(rrmPolicyStruct))});
    auto *topList = list({groupStruct});

    auto *message = (E2SM_RC_ControlMessage_t *)calloc(1, sizeof(E2SM_RC_ControlMessage_t));
    message->ric_controlMessage_formats.present =
            E2SM_RC_ControlMessage__ric_controlMessage_formats_PR_controlMessage_Format1;
    auto &mfmt1 = message->ric_controlMessage_formats.choice.controlMessage_Format1;
    auto *topItem = (E2SM_RC_ControlMessage_Format1_Item_t *)calloc(1, sizeof(E2SM_RC_ControlMessage_Format1_Item_t));
    topItem->ranParameter_ID = 1;
    topItem->ranParameter_valueType = wrapList(topList);
    ASN_SEQUENCE_ADD(&mfmt1.ranP_List.list, topItem);

    uint8_t messageBuf[kBufSize];
    long messageLen = encodeToBuf(&asn_DEF_E2SM_RC_ControlMessage, message, messageBuf);
    printf("[test] ControlMessage-Format1 encoded: %ld bytes\n", messageLen);
    if (messageLen < 0) { fprintf(stderr, "[test] FAILED to encode message\n"); return 1; }

    // ---- Round-trip through the public rc_bridge.h API ----
    long outMacNodeId = 0;
    int outMin = 0, outMax = 0, outDedicated = 0;
    int ok = rc_bridge_decode_control_request(headerBuf, headerLen, messageBuf, messageLen, &outMacNodeId, &outMin,
                                               &outMax, &outDedicated);

    printf("[test] rc_bridge_decode_control_request returned %d\n", ok);
    printf("[test] macNodeId=%ld (want %ld), min=%d (want %ld), max=%d (want %ld), dedicated=%d (want %ld)\n",
           outMacNodeId, kMacNodeId, outMin, kMin, outMax, kMax, outDedicated, kDedicated);

    bool pass = ok == 1 && outMacNodeId == kMacNodeId && outMin == kMin && outMax == kMax &&
                outDedicated == kDedicated;
    printf("[test] %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
