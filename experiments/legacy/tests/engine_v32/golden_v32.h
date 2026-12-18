#pragma once
// Frozen v3.2-B16 golden node counts (protocol fingerprint 0xD6D3B319, late bank 0). One entry per golden vector id 1..24
// (ogr29_spec::GOLDEN_VECTORS_20 then GOLDEN_VECTORS_OGR30). Emitted by 'engine_tests_v32 golden --emit' (CPU engine = scalar reference,
// node for node) and reviewed; the solution set (found, first length, XOR digest) of every vector equals the frozen v3.1 one.
// These are separate from the v3.1 values (data/golden/frozen_values.txt), which stay unchanged.
namespace golden_v32 {
static const unsigned long long NODES[24] = {
    760045ULL, 7672974ULL, 734053ULL, 5580873ULL, 522943ULL, 9257660ULL,
    26020411ULL, 686540ULL, 422614ULL, 719494ULL, 1760485ULL, 42205ULL,
    54246ULL, 2157ULL, 46852ULL, 29186ULL, 4682402ULL, 276207ULL,
    50886ULL, 165904ULL, 552ULL, 0ULL, 278285ULL, 1516489ULL
};
static const unsigned long long SUM_20 = 59488137ULL;      // golden-20 (v3.1: 43,038,540)
static const unsigned long long SUM_OGR30 = 1795326ULL;   // 4 OGR-30 vectors (v3.1: 3,527,551)

static const unsigned long long SELFTEST_32 = 30269657ULL;   // 32 dnetc first-hit selftests (v3.1: 36,693,580); set from the reviewed GPU == host-reference run
static const unsigned long long CTRLC_500 = 8330887394ULL;      // 500-stub campaign of the GPU ctrl-break test (v3.1: 12,605,285,782)
}
