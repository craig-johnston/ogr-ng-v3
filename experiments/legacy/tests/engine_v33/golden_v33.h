#pragma once
// v3.3 golden node counts (G1 at d* for every order; C2 for order 29). One entry per golden vector id 1..24 (ogr29_spec::GOLDEN_VECTORS_20 then
// GOLDEN_VECTORS_OGR30). Emitted by 'engine_tests_v33 golden --emit' (CPU engine = scalar reference, node for node) and reviewed; the solution set (found, first length,
// XOR digest) of every vector equals the frozen v3.1 one. Separate from the v3.1 values (data/golden/frozen_values.txt) and the v3.2 values (golden_v32.h), which stay unchanged.
// The fingerprint of a core is per order (docs/SPEC_V33.md section 5); these vectors span orders 25..30.
namespace golden_v33 {
static const unsigned long long NODES[24] = {
    749218ULL, 7672974ULL, 732676ULL, 5546592ULL, 496030ULL, 9257658ULL,
    25944224ULL, 682984ULL, 419497ULL, 719494ULL, 1755737ULL, 42205ULL,
    53333ULL, 2107ULL, 45827ULL, 28546ULL, 4677715ULL, 275986ULL,
    49292ULL, 163142ULL, 552ULL, 0ULL, 275381ULL, 1508832ULL
};
static const unsigned long long SUM_20 = 59315237ULL;      // golden-20 (v3.2: 59,488,137; v3.1: 43,038,540)
static const unsigned long long SUM_OGR30 = 1784765ULL;   // 4 OGR-30 vectors (v3.2: 1,795,326; v3.1: 3,527,551)
}
