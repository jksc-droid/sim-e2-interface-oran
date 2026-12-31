/*
 * rc_bridge.h
 *
 * Public, ASN.1-free interface to the E2SM-RC encoding/decoding helpers
 * vendored from e2sim/e2sm_examples/rc_e2sm (src/rc), built into the
 * standalone libe2sim_rc.so with hidden symbol visibility.
 *
 * Why this exists: same rationale as kpm_bridge.h -- rc_e2sm ships its own
 * local copy of the E2SM-RC ASN.1 types (src/ASN1c, generated from
 * e2sm-rc-v5.00.asn + the E2SM-COMMON-IEs module it imports), separate from
 * both the main e2sim/src/ASN1c tree (E2AP types) and kpm_e2sm's own local
 * E2SM-KPM ASN.1 types. Callers that link more than one of these together
 * must never see more than one ASN.1 type set in the same translation unit
 * or the same globally-visible symbol table. This header only exposes
 * primitive types (uint8_t*, long, int) so E2AgentApp.cc never needs to
 * include rc_e2sm's local ASN1c headers.
 *
 * Scope: only E2SM-RC Style 2 / Action 6 (RRM Policy Ratio -- per-UE PRB
 * quota: min/max/dedicated ratio, 0-100) is supported. Any other
 * style/action is rejected by rc_bridge_decode_control_request() (returns
 * 0) rather than attempting to generically decode E2SM-RC's full
 * RANParameter grammar -- same pragmatic, single-purpose-decoder pattern
 * already used by kpm_bridge_decode_action_definition() for E2SM-KPM.
 */

#ifndef E2SIM_RC_BRIDGE_H
#define E2SIM_RC_BRIDGE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__) || defined(__clang__)
  #define RC_BRIDGE_EXPORT __attribute__((visibility("default")))
#else
  #define RC_BRIDGE_EXPORT
#endif

/*
 * E2SM-RC RAN Function Description, advertised via register_e2sm() at E2
 * Setup. Declares only Style 2 ("RRM Policy Ratio Control"), Action 6.
 * Encodes (ASN.1 Aligned PER) one E2SM-RC-RANFunctionDefinition PDU and
 * returns the encoded length via *out_buf (caller must free() it), or -1
 * on failure.
 */
RC_BRIDGE_EXPORT long rc_bridge_ran_function_description(uint8_t **out_buf);

/*
 * Encodes a RIC Control Request's ricControlHeader + ricControlMessage
 * octet strings for Style 2 / Action 6 (RRM Policy Ratio), the mirror of
 * rc_bridge_decode_control_request() below -- for a test client acting as
 * the RIC/xApp side (this E2 Node's own onControlRequest never calls this;
 * it only decodes). mac_node_id is encoded as ueID.gNB-DU-UEID.gNB-CU-UE-
 * F1AP-ID (same convention as the decoder and as kpm_bridge's Style 2).
 * min/max/dedicated_prb_ratio are RANParameter-ID 11/12/13 under the same
 * RRM-Policy/Group/Member-List wrapper shape rc_bridge_decode_control_request
 * expects (S-NSSAI, ID 8, is deliberately omitted -- a real Structure-in-
 * Structure bug in this project's asn1c fork fails to encode it at this
 * depth; the decoder doesn't require it).
 *
 * On success (return 1) *header_buf_out/*message_buf_out are malloc'd
 * (caller must free() both) and *header_len_out/*message_len_out set.
 * Returns 0 if encoding either PDU fails.
 */
RC_BRIDGE_EXPORT int rc_bridge_encode_control_request_style2(long mac_node_id,
                                                               int min_prb_ratio,
                                                               int max_prb_ratio,
                                                               int dedicated_prb_ratio,
                                                               uint8_t **header_buf_out, long *header_len_out,
                                                               uint8_t **message_buf_out, long *message_len_out);

/*
 * Decodes a RIC Control Request's ricControlHeader + ricControlMessage
 * octet strings for Style 2 / Action 6 only.
 *
 * On success (return 1): *mac_node_id_out is set from
 * ueID.gNB-DU-UEID.gNB-CU-UE-F1AP-ID (same convention already used by
 * kpm_bridge_decode_action_definition for E2SM-KPM Style 2), and
 * *min_prb_ratio_out / *max_prb_ratio_out / *dedicated_prb_ratio_out are
 * set from the RANParameter tree's Min/Max/Dedicated PRB Ratio leaves
 * (RANParameter-ID 11/12/13; the enclosing RRM-Policy/Group/Member-List/
 * PLMN/S-NSSAI structure, IDs 1-2-3-5-6-7-8-9-10, is walked but not
 * otherwise validated -- this E2 Node has no multi-slice/multi-PLMN
 * concept to check it against).
 *
 * Returns 0 if either buffer doesn't decode, the header isn't Format1 with
 * ric-Style-Type==2/ric-ControlAction-ID==6, the ueID isn't gNB-DU-UEID, or
 * the message doesn't contain all three PRB ratio leaves.
 */
RC_BRIDGE_EXPORT int rc_bridge_decode_control_request(const uint8_t *header_buf, long header_len,
                                                       const uint8_t *message_buf, long message_len,
                                                       long *mac_node_id_out,
                                                       int *min_prb_ratio_out,
                                                       int *max_prb_ratio_out,
                                                       int *dedicated_prb_ratio_out);

/*
 * SIMU5G vendor extension of Style 2 / Action 6: the same RRM-Policy tree, but for ONE DRB of the UE and
 * with DL ratios in PER MILLE of the cell's PRBs (0-1000). The standard leaves 11/12/13 (percent, whole
 * UE) are replaced by RANParameter-IDs 1001 (DRB ID), 1002 (min), 1003 (max) and 1004 (dedicated), so
 * neither decoder accepts the other one's message.
 */
RC_BRIDGE_EXPORT int rc_bridge_encode_control_request_drb(long mac_node_id, int drb_id,
                                                           int min_permille, int max_permille, int dedicated_permille,
                                                           uint8_t **header_buf_out, long *header_len_out,
                                                           uint8_t **message_buf_out, long *message_len_out);

/* Returns 1 on success, 0 if it is not the per-DRB form (e.g. a standard per-UE request). */
RC_BRIDGE_EXPORT int rc_bridge_decode_control_request_drb(const uint8_t *header_buf, long header_len,
                                                           const uint8_t *message_buf, long message_len,
                                                           long *mac_node_id_out, int *drb_id_out,
                                                           int *min_permille_out, int *max_permille_out,
                                                           int *dedicated_permille_out);

#ifdef __cplusplus
}
#endif

#endif /* E2SIM_RC_BRIDGE_H */
