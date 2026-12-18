// Windows-only self-check: the portable copies in dist_common.h must equal the frozen spec header (not edited, only included here).
#include "../../src/spec/ogr29_canonical_spec.h"
#include <cstdio>
#include <cstring>
int spec_check() {
    extern const int* dist_lb_table(); extern const int* dist_target_table(); extern int dist_max_order();
    int bad = 0;
    for (int i = 0; i < 32; ++i) if (dist_lb_table()[i] != ogr29_spec::PROVEN_OGR_LB[i]) { printf("PROVEN_OGR_LB mismatch at %d\n", i); ++bad; }
    for (int i = 0; i < 32; ++i) if (dist_target_table()[i] != ogr29_spec::DEFAULT_TARGET_LEN[i]) { printf("DEFAULT_TARGET_LEN mismatch at %d\n", i); ++bad; }
    if (dist_max_order() != ogr29_spec::MAX_CANON_MARKS_V31) { printf("max order %d differs from the spec's MAX_CANON_MARKS_V31 %d\n", dist_max_order(), ogr29_spec::MAX_CANON_MARKS_V31); ++bad; }
    extern unsigned crc32_local_probe(const void*, size_t);
    char buf[300]; for (int i = 0; i < 300; ++i) buf[i] = (char)(i * 31 + 7);
    if (crc32_local_probe(buf, 300) != ogr29_spec::crc32_bytes(buf, 300)) { printf("crc mismatch\n"); ++bad; }
    printf("selfcheck: PROVEN_OGR_LB, DEFAULT_TARGET_LEN, the maximum order and CRC-32 %s the frozen spec header\n", bad ? "DIFFER from" : "match");
    return bad;
}
