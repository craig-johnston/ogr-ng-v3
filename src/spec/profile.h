#pragma once
// ============================================================================
// OGR-NG v3: the late price rule (src/spec/late_rule.h) plus two pre-count node rules (src/spec/rules.h): G1, the central pair test at node depth d* (every order), and
// C2, the suffix span screen (order 29 only, an optional rule that is off in the final cores; see experiments/EXPERIMENTS.md). File: src/spec/profile.h. Specification: docs/SPEC.md.
//
// The rule set of src/spec/late_rule.h is not modified here: everything that is not named in this file is that rule set
// (tables, late bank, per-node limit function). Results of different rule sets never merge: distinct per-order fingerprint,
// checkpoint magic lines (OGR_NG3_CHECKPOINT_*) and C++ names.
//
// One core per order, one templated source: the engines take the order from the stub (nMarks) and select the rule set with `core_config(order)`; the
// fingerprint of a core binds the order, its ceiling, the rule flags and the C2 table:
//   fingerprint(order) = CRC-32 of 11 little-endian u32 words
//     { 33, choose_bits, wt_minlen_crc, minlen_tbl_crc, u8_29_crc, u8_30_crc, late_bank_text_crc, LATE_RULES_WORD, rules33(order), ceiling(order), c2_crc(order) }
//   rules33(order) = 0x33000000 | order << 8 | (c2 ? 2 : 0) | 1        (1 = G1 pair test at d*, pre-count)
//   c2_crc(order)  = CRC-32 of the five C2 spans as little-endian u32 words (0 where C2 is off)
// The "final" cores are orders 29 and 30; other orders (tests, order-n campaigns) are instances of the same source with their own fingerprints and
// ceilings (DEFAULT_TARGET_LEN) and G1 only.
// ============================================================================
#include "late_rule.h"
#include "rules.h"

namespace ogr_profile {

using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
using ogr_spec::CanonicalSpecTables;
namespace rules = ogr_rules;


static constexpr u32 PROFILE_VERSION = 33;
static constexpr u32 G1_PAIR_PRE = 1;       // rules word bit: central pair test at d*, before the node is counted
static constexpr u32 C2_ON = 2;             // rules word bit: C2 suffix span screen

struct CoreConfig {
    int  order;        // marks
    int  ceiling;      // inclusive length ceiling (DEFAULT_TARGET_LEN)
    bool c2;           // C2 active
    int  dstar;        // node depth of the G1 test
    int  c2_dmax;      // deepest node depth screened by C2 (0 if off)
};

static inline CoreConfig core_config(int order) {
    CoreConfig c{};
    c.order = order;
    c.ceiling = (order >= 1 && order <= 31) ? ogr_spec::DEFAULT_TARGET_LEN[order - 1] : 0;
    c.c2 = (order == rules::C2_ORDER);
    c.dstar = rules::dstar(order - 1);
    c.c2_dmax = c.c2 ? rules::c2_dmax(order - 1) : 0;
    return c;
}

static inline u32 rules_word(int order) {
    const CoreConfig c = core_config(order);
    return 0x33000000u | ((u32)order << 8) | (c.c2 ? C2_ON : 0u) | G1_PAIR_PRE;
}

static inline u32 c2_table_crc(int order) {
    if (!core_config(order).c2) return 0u;
    u8 le[20];
    for (int i = 0; i < 5; ++i) for (int b = 0; b < 4; ++b) le[4 * i + b] = (u8)(((u32)rules::C2_SPAN[i] >> (8 * b)) & 0xFFu);
    return ogr_spec::crc32_bytes(le, sizeof(le));
}

// Fingerprint of the core of `order` for a given table set (the CRCs of the tables enter unchanged).
static inline u32 compute_protocol_from_crcs(int order, u32 choose_bits, u32 wt_minlen, u32 minlen_tbl, u32 u8_29, u32 u8_30, u32 bank_text_crc32) {
    const u32 words[11] = { PROFILE_VERSION, choose_bits, wt_minlen, minlen_tbl, u8_29, u8_30, bank_text_crc32, ogr_late::LATE_RULES_WORD,
                            rules_word(order), (u32)core_config(order).ceiling, c2_table_crc(order) };
    u8 le[44];
    for (int i = 0; i < 11; ++i) for (int b = 0; b < 4; ++b) le[4 * i + b] = (u8)((words[i] >> (8 * b)) & 0xFFu);
    return ogr_spec::crc32_bytes(le, sizeof(le));
}
static inline u32 compute_protocol_spec_crc32(int order, const CanonicalSpecTables& s, u32 bank_text_crc32) {
    return compute_protocol_from_crcs(order, (u32)s.choose_bits, s.crc32_wt_minlen, s.crc32_minlen_tbl, s.crc32_u8_29, s.crc32_u8_30, bank_text_crc32);
}

// Fingerprint of the core of `order` from the pinned table CRCs (no tables needed): what every OGR-NG v3 result, checkpoint and range file of that order must carry.
static inline u32 core_fingerprint(int order) {
    return compute_protocol_from_crcs(order, 16u, ogr_spec::EXPECTED_CRC32_WT_MINLEN, ogr_spec::EXPECTED_CRC32_B16_MINLEN, ogr_spec::EXPECTED_CRC32_B16_U8_29,
                                          ogr_spec::EXPECTED_CRC32_B16_U8_30, ogr_late::EXPECTED_LATE_BANK_0_TEXT_CRC32);
}

// Pinned fingerprints of the final cores (the tables are used unchanged: B16 only).
// The values are checked at load by CpuEngine::init and by the GPU engine; a mismatch is fatal.
#if OGR_C2_OPTION
static constexpr u32 EXPECTED_N29_SPEC_CRC32 = 0x49708AFEu;   // option build: G1 + C2
#else
static constexpr u32 EXPECTED_N29_SPEC_CRC32 = 0xA231A791u;   // G1 only (final profile)
#endif
static constexpr u32 EXPECTED_N30_SPEC_CRC32 = 0x4BB08FBEu;

}  // namespace ogr_profile
