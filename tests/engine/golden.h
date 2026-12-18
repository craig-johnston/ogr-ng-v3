#pragma once
// OGR-NG v3 golden node counts (G1 at d* for every order; C2 for order 29). One entry per golden vector id 1..24 (ogr_spec::GOLDEN_VECTORS_20 then
// GOLDEN_VECTORS_OGR30). Emitted by 'engine_tests golden --emit' (CPU engine = scalar reference, node for node) and reviewed; the solution set (found, first length,
// XOR digest) of every vector equals the pinned one. Separate from the node totals in data/golden/golden_values.txt and from golden_fixtures.h, which stay unchanged.
// The fingerprint of a core is per order (docs/SPEC.md section 10); these vectors span orders 25..30.
namespace golden {
static const unsigned long long NODES[24] = {
    749218ULL, 7672974ULL, 732676ULL, 5546592ULL, 496030ULL, 9257658ULL,
    25944224ULL, 682984ULL, 419497ULL, 719494ULL, 1755737ULL, 42205ULL,
    53333ULL, 2107ULL, 45827ULL, 28546ULL, 4677715ULL, 275986ULL,
    49292ULL, 163142ULL, 552ULL, 0ULL, 275381ULL, 1508832ULL
};
static const unsigned long long SUM_20 = 59315237ULL;      // golden-20 (: 59,488,137;: 43,038,540)
static const unsigned long long SUM_OGR30 = 1784765ULL;   // 4 OGR-30 vectors (: 1,795,326;: 3,527,551)
}
