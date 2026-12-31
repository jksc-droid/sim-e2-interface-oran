/*
 * kpm_bridge.h
 *
 * Public, ASN.1-free interface to the E2SM-KPM encoding helpers vendored
 * from e2sim/e2sm_examples/kpm_e2sm (encode_kpm.cpp/.hpp), built into the
 * standalone libe2sim_kpm.so with hidden symbol visibility.
 *
 * Why this exists: kpm_e2sm ships its own local copy of the E2SM-KPM ASN.1
 * types (src/ASN1c, generated from e2sm-kpm-v4.00.asn + the E2SM-COMMON-IEs
 * module it imports), separate from the main e2sim/src/ASN1c tree (E2AP
 * types, a different generation/toolchain). Callers that also link the main
 * e2sim library (for E2AP/SCTP) must never see both ASN.1 type sets in the
 * same translation unit or the same globally-visible symbol table, or
 * duplicate/incompatible definitions of shared ASN.1 runtime symbols
 * (asn_DEF_OCTET_STRING, etc.) could collide at link/runtime. This header
 * only exposes primitive types (uint8_t*, long) so E2AgentApp.cc never needs
 * to include kpm_e2sm's local ASN1c headers.
 */

#ifndef E2SIM_KPM_BRIDGE_H
#define E2SIM_KPM_BRIDGE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The whole library is built with -fvisibility=hidden; this restores
 * default (exported) visibility for just these entry points.
 */
#if defined(__GNUC__) || defined(__clang__)
  #define KPM_BRIDGE_EXPORT __attribute__((visibility("default")))
#else
  #define KPM_BRIDGE_EXPORT
#endif

/*
 * Every kpm_bridge_* encode function below encodes (ASN.1 Aligned PER) one
 * E2SM-KPM PDU and returns the encoded length via *out_buf (caller must
 * free() it), or -1 on failure (in which case *out_buf is left untouched).
 */

/*
 * E2SM-KPM RAN Function Description, advertised via register_e2sm() at E2
 * Setup. Declares Style 1 (cell PRB usage, ActionDefinition-Format1) and
 * Style 2 (per-UE non-GBR delay/PDR, ActionDefinition-Format2).
 */
KPM_BRIDGE_EXPORT long kpm_bridge_ran_function_description(uint8_t **out_buf);

/*
 * E2SM-KPM Indication Header (Format 1). v4.00's header carries only
 * timestamp/metadata strings -- no cell/gNB identity (that lives at the
 * E2AP/E2 Node level, not duplicated in the KPM payload in this version).
 * sender_name: free-form string identifying this E2 Node instance.
 */
KPM_BRIDGE_EXPORT long kpm_bridge_indication_header(const char *sender_name, uint8_t **out_buf);

/* Style 1 (cell-level) Indication Message: aggregate PRB usage for the cell. */
KPM_BRIDGE_EXPORT long kpm_bridge_style1_message(long dl_prb_usage, long ul_prb_usage, uint8_t **out_buf);

/*
 * Style 2 (per-UE) Indication Message: non-GBR delay (ms) and PDR (ppm),
 * DL and UL, plus the UE's QFI (5G QoS Flow Identifier, of its default DRB
 * -- -1 if unavailable), for the UE this subscription's
 * ActionDefinition-Format2.ueID identified (see
 * kpm_bridge_decode_action_definition).
 */
KPM_BRIDGE_EXPORT long kpm_bridge_style2_message(long dl_delay_ms, long ul_delay_ms, long dl_pdr_ppm,
                                                  long ul_pdr_ppm, long qfi, uint8_t **out_buf);

/*
 * Decodes a RIC Action Definition (from a RICsubscriptionRequest's
 * ricActionDefinition octet string) to find out which report style it's
 * asking for.
 *
 * Returns 1 for Format1 (Style 1, cell-level -- *mac_node_id_out untouched),
 * 2 for Format2 (Style 2, per-UE -- *mac_node_id_out is set), or 0 if the
 * buffer doesn't decode, or decodes to a format/UE-identity this bridge
 * doesn't support.
 *
 * UE identity convention: the subscriber is expected to address a UE by
 * putting its Simu5G MacNodeId in ueID.gNB-DU-UEID.gNB-CU-UE-F1AP-ID. This
 * matches the reference xApp's own UEID packing
 * (e2sm_kpm_packer.py::_pack_ue_id_list, unmodified) -- 'gNB-DU-UEID' with
 * a plain F1AP-ID integer, not the core-network-heavy 'gNB-UEID' (which
 * requires a mandatory AMF-UE-NGAP-ID/GUAMI that Simu5G, with no AMF/NGAP
 * modeled, has no real value for).
 */
KPM_BRIDGE_EXPORT int kpm_bridge_decode_action_definition(const uint8_t *buf, long len, long *mac_node_id_out);

/*
 * Builds an ActionDefinition-Format2 (Style 2, per-UE subscribe request) for
 * a RIC/xApp client to send in a RICsubscriptionRequest -- the encode-side
 * mirror of kpm_bridge_decode_action_definition, targeting mac_node_id via
 * the same ueID.gNB-DU-UEID.gNB-CU-UE-F1AP-ID convention.
 */
KPM_BRIDGE_EXPORT long kpm_bridge_encode_action_definition_style2(long mac_node_id, uint8_t **out_buf);

/*
 * Decodes a Style 2 RIC Indication Message (ricIndicationMessage octet
 * string) back into the 5 values kpm_bridge_style2_message encodes, in the
 * same order: DL delay (ms), UL delay (ms), DL PDR (ppm), UL PDR (ppm),
 * QFI. Returns 1 on success (all 5 values found and integer-typed), 0
 * otherwise (out params left untouched).
 */
KPM_BRIDGE_EXPORT int kpm_bridge_decode_style2_message(const uint8_t *buf, long len, long *dl_delay_ms_out,
                                                         long *ul_delay_ms_out, long *dl_pdr_ppm_out,
                                                         long *ul_pdr_ppm_out, long *qfi_out);

/*
 * SIMU5G vendor report "cell DRB table": ONE Indication per period with one row per DRB of the cell
 * (all UEs), so that an xApp sees the whole cell at the same instant. Subscribed with an
 * ActionDefinition-Format1 (no UE) whose first measurement name starts with "SIMU5G.Drb.";
 * kpm_bridge_decode_action_definition() returns KPM_BRIDGE_STYLE_CELL_DRB for it (Format1 with any
 * other name is still Style 1). The Indication is a plain IndicationMessage-Format1 where each
 * MeasurementDataItem is a DRB (not a granularity period, as in the standard): this is a
 * documented extension, like the "SIMU5G.*" names.
 *
 * Columns, all INTEGER; KPM_BRIDGE_NO_VALUE is sent as noValue (no sample in the period):
 */
#define KPM_BRIDGE_STYLE_CELL_DRB 101
#define KPM_BRIDGE_NO_VALUE (-1LL)
enum kpm_bridge_drb_col {
  KPM_DRB_TIME_MS = 0,      /* end of the period, simulated time */
  KPM_DRB_UE,               /* Simu5G MacNodeId */
  KPM_DRB_DRB,
  KPM_DRB_GBR,              /* 1 = GBR / delay-critical GBR */
  KPM_DRB_PDB_MS,
  KPM_DRB_PRIORITY,
  KPM_DRB_DL_DELAY_US,      /* mean over the period; noValue without packets */
  KPM_DRB_DL_BUFFER_BYTES,
  KPM_DRB_DL_VOL_BYTES,
  KPM_DRB_DL_PRBS,          /* PRBs granted in the period */
  KPM_DRB_DL_BYTES_PER_PRB_MILLI, /* x1000; noValue if never scheduled */
  KPM_DRB_CELL_DL_PRBS,     /* PRBs granted to all DRBs in the period */
  KPM_DRB_COLS
};

/* values: n_rows x KPM_DRB_COLS, row by row. */
KPM_BRIDGE_EXPORT long kpm_bridge_cell_drb_message(const long long *values, int n_rows, long period_ms,
                                                    uint8_t **out_buf);

/* Returns the number of rows written to values_out (room for max_rows), or -1 if it doesn't decode. */
KPM_BRIDGE_EXPORT int kpm_bridge_decode_cell_drb_message(const uint8_t *buf, long len, long long *values_out,
                                                          int max_rows);

/* Subscription side (xApp) of the report above. */
KPM_BRIDGE_EXPORT long kpm_bridge_encode_action_definition_cell_drb(long period_ms, uint8_t **out_buf);

/* Frees a buffer returned through out_buf (for callers without this C runtime's free(), e.g. ctypes). */
KPM_BRIDGE_EXPORT void kpm_bridge_free(uint8_t *buf);

#ifdef __cplusplus
}
#endif

#endif /* E2SIM_KPM_BRIDGE_H */
