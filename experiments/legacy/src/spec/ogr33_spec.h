#pragma once
// ============================================================================
// OGR-NG v3.3 profile: v3.2 plus two pre-count node rules (src/spec/ogr33_rules.h): G1, the central pair test at node depth d* (every order), and
// C2, the suffix span screen (order 29 only, premises A1 and A2). File: src/spec/ogr33_spec.h. Specification: docs/SPEC_V33.md.
//
// v3.2 (src/spec/ogr32_spec.h, fingerprint 0xD6D3B319) is not edited and not modified in place: everything that is not named here is the v3.2 rule set
// (tables, late bank, per-node limit function). A v3.3 result never merges with a v3.1 or v3.2 one: distinct profile version, per-order fingerprint,
// checkpoint magic lines (OGR_V33_CHECKPOINT_*) and C++ names.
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
#include "ogr32_spec.h"
#include "ogr33_rules.h"

namespace ogr33_spec {

using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
using ogr29_spec::CanonicalSpecTables;
namespace rules = ogr33_rules;

static_assert(!ogr32_spec::EXPERIMENTAL_PROFILE, "v3.3 is built on the pinned v3.2 rule set");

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
    c.ceiling = (order >= 1 && order <= 31) ? ogr29_spec::DEFAULT_TARGET_LEN[order - 1] : 0;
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
    return ogr29_spec::crc32_bytes(le, sizeof(le));
}

// Fingerprint of the core of `order` for a given table set (the CRCs of the v3.2 tables enter unchanged).
static inline u32 compute_protocol_v33_from_crcs(int order, u32 choose_bits, u32 wt_minlen, u32 minlen_tbl, u32 u8_29, u32 u8_30, u32 bank_text_crc32) {
    const u32 words[11] = { PROFILE_VERSION, choose_bits, wt_minlen, minlen_tbl, u8_29, u8_30, bank_text_crc32, ogr32_spec::LATE_RULES_WORD,
                            rules_word(order), (u32)core_config(order).ceiling, c2_table_crc(order) };
    u8 le[44];
    for (int i = 0; i < 11; ++i) for (int b = 0; b < 4; ++b) le[4 * i + b] = (u8)((words[i] >> (8 * b)) & 0xFFu);
    return ogr29_spec::crc32_bytes(le, sizeof(le));
}
static inline u32 compute_protocol_spec_crc32_v33(int order, const CanonicalSpecTables& s, u32 bank_text_crc32) {
    return compute_protocol_v33_from_crcs(order, (u32)s.choose_bits, s.crc32_wt_minlen, s.crc32_minlen_tbl, s.crc32_u8_29, s.crc32_u8_30, bank_text_crc32);
}

// Fingerprint of the core of `order` from the pinned v3.2 table CRCs (no tables needed): what every v3.3 result, checkpoint and range file of that order must carry.
static inline u32 core_fingerprint(int order) {
    return compute_protocol_v33_from_crcs(order, 16u, ogr29_spec::EXPECTED_V31_CRC32_WT_MINLEN, ogr29_spec::EXPECTED_V31_CRC32_B16_MINLEN, ogr29_spec::EXPECTED_V31_CRC32_B16_U8_29,
                                          ogr29_spec::EXPECTED_V31_CRC32_B16_U8_30, ogr32_spec::EXPECTED_V32_LATE_BANK_0_TEXT_CRC32);
}

// Pinned fingerprints of the final cores (the v3.2 tables are used unchanged: B16 only).
// The values are checked at load by CpuV33Engine::init and by the GPU engine; a mismatch is fatal.
static constexpr u32 EXPECTED_V33_N29_SPEC_CRC32 = 0x49708AFEu;
static constexpr u32 EXPECTED_V33_N30_SPEC_CRC32 = 0x4BB08FBEu;

// Per-node limit: unchanged from v3.2 (G1 and C2 are node tests, evaluated by the engines before the node is counted).
static inline int compute_canonical_child_limit_v33(
    const CanonicalSpecTables& spec, const ogr32_spec::LateBank* bank, int nMarks, int next_d, int mark, int half_mark, int half2_mark,
    const u64* nd, const u64* nc, int fb_nc, int last_gap)
{
    return ogr32_spec::compute_canonical_child_limit_v32(spec, bank, nMarks, next_d, mark, half_mark, half2_mark, nd, nc, fb_nc, last_gap);
}

}  // namespace ogr33_spec
