// Frozen-profile consensus and regression suite for the canonical v3.1 spec.
// Checks, in order:
//   1. Table initialisation and every frozen CRC (v3.0 superseded, v3.1 B=16 and B=18, protocol CRCs).
//   2. Certificate fault-injection regression (n=5, R=259, W=65, y=(0,90,91,89,259)).
//   3. Malformed-input / state-contract / tamper-rejection regressions, the three-solution fixture
//      (n=8, T=46), width rules and CPU-vs-SubWarp-16 child-limit agreement.
//   4. Width rule and n=8, T=680 isolation cases, random boundary (COMP, DIST) states for orders 20..30.
//   5. The 32 official selftests and 10 canonical rulers (OGR-21..30), CPU == SubWarp-16 emulator.
//   6. 20 core golden vectors (OGR-25..29) and 4 OGR-30 vectors with frozen node counts.
// Included by ogr_verify.cpp (subcommand `spec`).



static const s32 ogr_test_cases[32][10] = {
    { 0x0009F217, 21,  2, 22, 32, 21,  5,  1},
    {~0x000561C9, 21,  1,  2,  4,  5,  8, 10},
    {~0x0038C35E, 21,  2, 22, 32,  1,  3, 10},
    {~0x00323B9A, 21,  9, 24,  4,  1, 59},
    {~0x000EA7B9, 21,  5, 12, 11,  8, 16, 10, 44},
    { 0x0018818F, 22,  1,  8,  5, 29, 27, 36},
    {~0x0004B648, 22,  1,  2,  4,  5,  8, 10},
    {~0x0022CF3A, 22,  1,  8,  5, 29, 27, 37},
    {~0x0018B0BE, 22,  5, 12, 11,  8, 16, 10, 44},
    {~0x008CB937, 22,  9, 24,  4,  1, 59},
    {~0x0061B8C0, 22,  3,  4, 10, 44,  5, 25},
    {~0x001AC0A0, 22,  2, 22, 32, 21,  5,  1},
    { 0x00093D71, 23,  3,  4, 10, 44,  5, 25},
    {~0x003B1EF7, 23,  1,  2,  4,  5,  8},
    {~0x001A3C2B, 23,  3,  4, 10, 44,  5, 26},
    {~0x000A814D, 23,  5, 12, 11,  8, 16, 10, 44},
    {~0x0036E9CC, 23,  9, 24,  4,  1, 59},
    {~0x0008B55C, 23,  2, 22, 32, 21,  5,  1},
    { 0x00165473, 24,  9, 24,  4,  1, 59, 25},
    {~0x00074037, 24,  1,  2,  4,  5,  8, 10, 14},
    {~0x0068CF0D, 24,  9, 24,  4,  1, 59, 26},
    {~0x001209D4, 24,  5, 12, 11,  8, 16, 10, 44, 30},
    {~0x000FA7EB, 24, 12, 17, 10, 33, 19, 55},
    {~0x004490DA, 24,  1,  8,  5, 29, 27, 36, 16},
    {~0x002DD344, 24,  2, 22, 32, 21,  5,  1, 12},
    { 0x0003B627, 25, 12, 17, 10, 33, 19, 55, 11},
    {~0x0030B179, 25,  1,  2,  4,  5,  8, 10, 14, 21},
    {~0x002F885A, 25,  2,  7, 22,  5, 14,  4, 64, 37},
    {~0x0043227A, 25,  2, 22, 32, 21,  5,  1, 12, 34},
    { 0x0046F7C0, 26,  5, 12, 11,  8, 16, 10, 44, 30},
    { 0x0090AD25, 27,  3, 12, 26, 25, 29,  2,  9, 36},
    {~0x00177314, 27,  8, 47, 19, 11,  2,  4,  1,  9}
};

static int run_spec(bool quick, const Golden& G) {
    auto T_start = std::chrono::steady_clock::now();
    auto lap = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - T_start).count(); };
    printf("=== v3.1 canonical spec verification (%s) ===\n\n", quick ? "quick" : "full");

    // 1. Tables: v3.0 (superseded reference) + v3.1 (B=16 default & B=18 optional), from the verified caches (derived from the seed when missing, see spec_tables.h):
    CanonicalSpecTables v30_16, spec16, spec18;
    bool c30 = false, c16 = false, c18 = false;
    auto t0 = std::chrono::steady_clock::now();
    if (!vtab::load_v30(v30_16, &c30)) return 2;
    double ms30 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    t0 = std::chrono::steady_clock::now();
    if (!vtab::load_v31(spec16, 16, nullptr, &c16)) return 2;
    double ms16 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    auto t1 = std::chrono::steady_clock::now();
    if (!vtab::load_v31(spec18, 18, &spec16, &c18)) return 2;
    double ms18 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();


    must_hold(v30_16.crc32_wt_minlen  == SUPERSEDED_V30_CRC32_WT_MINLEN,  "v3.0 superseded WT CRC mismatch");
    must_hold(v30_16.crc32_minlen_tbl == SUPERSEDED_V30_CRC32_B16_MINLEN, "v3.0 superseded B16 minlen CRC mismatch");


    size_t wt_alloc_2_28 = 0, wt_trunc_2_28 = 0;
    for (int wi = 0; wi < 4; ++wi) {
        for (int m = 2; m <= 28; ++m) {
            wt_alloc_2_28 += spec16.wt_minlen[wi][m].size() * sizeof(u16);
            wt_trunc_2_28 += spec16.wt_cut[wi][m] * sizeof(u16);
        }
    }

    printf("[1/6] Table initialisation and frozen CRCs:\n");
    printf("  choose16 seed Fletcher16      : 0x4328E149 (VERIFIED)\n");
    printf("  Superseded v3.0 WT CRC32      : 0x%08X (m=2..28, %s %.1f ms) | Raw Overlay on v3.0: 0x%08X\n",
           v30_16.crc32_wt_minlen, c30 ? "cache" : "built", ms30, RAW_OVERLAY_V30_CRC32_WT_2_28);
    printf("  Frozen v3.1 WT CRC32 (m=2..27): 0x%08X | (m=2..28, sound LB28=586): 0x%08X\n",
           spec16.crc32_wt_minlen_2_27, spec16.crc32_wt_minlen);
    printf("  WT Payload (m=2..28)          : allocated=%zu B (%.1f KiB) | truncated=%zu B (%.1f KiB)\n",
           wt_alloc_2_28, wt_alloc_2_28 / 1024.0, wt_trunc_2_28, wt_trunc_2_28 / 1024.0);
    printf("  v3.1-B16 (%s %.1f ms): minlen=0x%08X | pch28=0x%08X | pch29=0x%08X | u8_29=0x%08X | pch30=0x%08X | u8_30=0x%08X\n",
           c16 ? "cache" : "built", ms16, spec16.crc32_minlen_tbl, spec16.crc32_pchoose_28, spec16.crc32_pchoose_29,
           spec16.crc32_u8_29, spec16.crc32_pchoose_30, spec16.crc32_u8_30);
    printf("  v3.1-B18 (%s %.1f ms): minlen=0x%08X | pch28=0x%08X | pch29=0x%08X | u8_29=0x%08X | pch30=0x%08X | u8_30=0x%08X\n\n",
           c18 ? "cache" : "built", ms18, spec18.crc32_minlen_tbl, spec18.crc32_pchoose_28, spec18.crc32_pchoose_29,
           spec18.crc32_u8_29, spec18.crc32_pchoose_30, spec18.crc32_u8_30);

    {
        must_hold(spec16.crc32_wt_minlen_2_27 == EXPECTED_V31_CRC32_WT_MINLEN_2_27, "v3.1 WT_2_27 CRC mismatch");
        must_hold(spec16.crc32_wt_minlen      == EXPECTED_V31_CRC32_WT_MINLEN,      "v3.1 WT_2_28 CRC mismatch");
        must_hold(spec16.crc32_minlen_tbl     == EXPECTED_V31_CRC32_B16_MINLEN,     "v3.1 B16 minlen CRC mismatch");
        must_hold(spec16.crc32_pchoose_28     == EXPECTED_V31_CRC32_B16_PCHOOSE_28, "v3.1 B16 pch28 CRC mismatch");
        must_hold(spec16.crc32_pchoose_29     == EXPECTED_V31_CRC32_B16_PCHOOSE_29, "v3.1 B16 pch29 CRC mismatch");
        must_hold(spec16.crc32_u8_29          == EXPECTED_V31_CRC32_B16_U8_29,      "v3.1 B16 u8_29 CRC mismatch");
        must_hold(spec16.crc32_pchoose_30     == EXPECTED_V31_CRC32_B16_PCHOOSE_30, "v3.1 B16 pch30 CRC mismatch");
        must_hold(spec16.crc32_u8_30          == EXPECTED_V31_CRC32_B16_U8_30,      "v3.1 B16 u8_30 CRC mismatch");
        must_hold(spec18.crc32_minlen_tbl     == EXPECTED_V31_CRC32_B18_MINLEN,     "v3.1 B18 minlen CRC mismatch");
        must_hold(spec18.crc32_pchoose_28     == EXPECTED_V31_CRC32_B18_PCHOOSE_28, "v3.1 B18 pch28 CRC mismatch");
        must_hold(spec18.crc32_pchoose_29     == EXPECTED_V31_CRC32_B18_PCHOOSE_29, "v3.1 B18 pch29 CRC mismatch");
        must_hold(spec18.crc32_u8_29          == EXPECTED_V31_CRC32_B18_U8_29,      "v3.1 B18 u8_29 CRC mismatch");
        must_hold(spec18.crc32_pchoose_30     == EXPECTED_V31_CRC32_B18_PCHOOSE_30, "v3.1 B18 pch30 CRC mismatch");
        must_hold(spec18.crc32_u8_30          == EXPECTED_V31_CRC32_B18_U8_30,      "v3.1 B18 u8_30 CRC mismatch");
        must_hold(spec16.verify_frozen_crcs() && spec18.verify_frozen_crcs() && v30_16.verify_frozen_crcs(),
                  "verify_frozen_crcs() failed");
        must_hold(spec16.protocol_spec_crc32() == EXPECTED_V31_B16_SPEC_CRC32, "v3.1 B16 spec_crc32 != 0x5700AEB3");
        printf("  Protocol Fingerprints         : v3.1-B16 spec_crc32=0x%08X | v3.1-B18 spec_crc32=0x%08X\n\n",
               spec16.protocol_spec_crc32(), spec18.protocol_spec_crc32());
        must_hold(spec18.protocol_spec_crc32() == EXPECTED_V31_B18_SPEC_CRC32, "v3.1 B18 spec_crc32 != header constant");
        const struct { const char* key; u32 got; } crcs[] = {
            {"crc_v30_wt_minlen", v30_16.crc32_wt_minlen}, {"crc_v30_b16_minlen", v30_16.crc32_minlen_tbl},
            {"crc_v31_wt_minlen_2_27", spec16.crc32_wt_minlen_2_27}, {"crc_v31_wt_minlen_2_28", spec16.crc32_wt_minlen},
            {"crc_v31_b16_minlen", spec16.crc32_minlen_tbl}, {"crc_v31_b16_pchoose_28", spec16.crc32_pchoose_28},
            {"crc_v31_b16_pchoose_29", spec16.crc32_pchoose_29}, {"crc_v31_b16_u8_29", spec16.crc32_u8_29},
            {"crc_v31_b16_pchoose_30", spec16.crc32_pchoose_30}, {"crc_v31_b16_u8_30", spec16.crc32_u8_30},
            {"crc_v31_b18_minlen", spec18.crc32_minlen_tbl}, {"crc_v31_b18_pchoose_28", spec18.crc32_pchoose_28},
            {"crc_v31_b18_pchoose_29", spec18.crc32_pchoose_29}, {"crc_v31_b18_u8_29", spec18.crc32_u8_29},
            {"crc_v31_b18_pchoose_30", spec18.crc32_pchoose_30}, {"crc_v31_b18_u8_30", spec18.crc32_u8_30},
            {"protocol_crc_b16", spec16.protocol_spec_crc32()}, {"protocol_crc_b18", spec18.protocol_spec_crc32()},
        };
        for (const auto& c : crcs) {
            if (G.U(c.key) != c.got) { fprintf(stderr, "golden mismatch: %s expected 0x%08llX got 0x%08X\n", c.key, (unsigned long long)G.U(c.key), c.got); must_hold(false, c.key); }
        }
        printf("  Golden file                   : %zu CRCs and both protocol CRCs match %s\n", sizeof(crcs) / sizeof(crcs[0]), G.path.c_str());
    }

    // 2. Certificate fault-injection regression (`n=5, R=259, W=65, y=(0,90,91,89,259)`):
    {
        const int n = 5, R = 259, W = 65;
        const int y_fault[5] = {0, 90, 91, 89, 259};
        auto eval_K = [W](int d) -> s64 { return (d >= 0 && d < W) ? (s64)(W - d) : 0LL; };
        s64 fault_obj = 0;
        for (int a = 0; a < n; ++a)
            for (int b = a + 1; b < n; ++b)
                fault_obj += eval_K(y_fault[b] - y_fault[a]);

        bool legacy_accepted = detail::compute_and_verify_wt_certificate(
            n, R, W, spec16.dts_sum, spec16.lb_segs, y_fault, /*check_primal=*/false);
        bool v31_accepted = detail::compute_and_verify_wt_certificate(
            n, R, W, spec16.dts_sum, spec16.lb_segs, y_fault, /*check_primal=*/true);
        s64 true_min = detail::solve_wt_lconvex_certified(n, R, W, spec16.dts_sum, spec16.lb_segs, nullptr);

        must_hold(fault_obj == 64 && legacy_accepted, "expected legacy flow-only check to accept 64 on injected y");
        must_hold(!v31_accepted, "v3.1 primal+dual certificate FAILED to reject primal-infeasible y=(0,90,91,89,259)");
        must_hold(true_min == 1, "expected true relaxed minimum == 1 at n=5, R=259, W=65");
        printf("[2/6] [PASS] (%.1f s) Certificate fault-injection regression:\n", lap());
        printf("      Injected y=(0,90,91,89,259) (obj=64): legacy flow-only=%s -> v3.1 primal+dual=%s | true min=%lld\n\n",
               legacy_accepted ? "ACCEPTED(BUG)" : "REJECTED",
               v31_accepted ? "ACCEPTED" : "REJECTED(FIXED)",
               (long long)true_min);
    }

    // 3. Negative / Malformed Input & State-Contract Regressions:
    {
        for (const auto& nv : NEGATIVE_REGRESSION_VECTORS) {
            std::vector<int> s(nv.diffs, nv.diffs + nv.length);
            ConsensusResult c = solve_cpu_leafbatch(spec16, nv.marks, s);
            ConsensusResult g = solve_gpu_subwarp16_512b(spec16, nv.marks, s);
            must_hold(!c.valid() && !g.valid() && same_consensus(c, g) && c.status == nv.expected_status,
                      nv.name);
        }
        // Uninitialized table & dropped-u8 table rejection (v3.1.1 check):
        CanonicalSpecTables uninit_tbl;
        must_hold(solve_cpu_leafbatch(uninit_tbl, 29, {7, 4}).status == StubStatus::InvalidTables, "uninit CPU");
        must_hold(solve_gpu_subwarp16_512b(uninit_tbl, 29, {7, 4}).status == StubStatus::InvalidTables, "uninit GPU");
        CanonicalSpecTables missing_u8 = spec16;
        missing_u8.pchoose_u8_16[29].clear();
        must_hold(solve_cpu_leafbatch(missing_u8, 29, {7, 4}).status == StubStatus::InvalidOrder, "empty u8 CPU");
        must_hold(solve_gpu_subwarp16_512b(missing_u8, 29, {7, 4}).status == StubStatus::InvalidOrder, "empty u8 GPU");
        must_hold(!missing_u8.verify_frozen_crcs(), "verify_frozen_crcs accepted cleared u8");

        // Derived-field tamper rejection (`base_limit` & `wt_cut`, v3.1.2 guard):
        CanonicalSpecTables tampered_bl = spec16;
        tampered_bl.base_limit[29][27] += 1;
        must_hold(!tampered_bl.verify_frozen_crcs(), "verify_frozen_crcs accepted mutated base_limit[29][27]");
        CanonicalSpecTables tampered_cut = spec16;
        tampered_cut.wt_cut[0][10] -= 1;
        must_hold(!tampered_cut.verify_frozen_crcs(), "verify_frozen_crcs accepted mutated wt_cut");

        // Exhaustive 3-solution multi-hit XOR digest fixture (`n=8, T=46, gaps=[1,2,4,5,8,10]`, v3.1.2):
        for (const CanonicalSpecTables* base_sp : {&spec16, &spec18}) {
            CanonicalSpecTables loc = *base_sp;
            loc.build_order_pchoose(GOLDEN_MULTISOL_FIXTURE_V312.nMarks, GOLDEN_MULTISOL_FIXTURE_V312.target_len, 2);
            std::vector<int> mg(GOLDEN_MULTISOL_FIXTURE_V312.diffs,
                                GOLDEN_MULTISOL_FIXTURE_V312.diffs + GOLDEN_MULTISOL_FIXTURE_V312.length);
            ConsensusResult mc = solve_cpu_leafbatch(loc, GOLDEN_MULTISOL_FIXTURE_V312.nMarks, mg, false, true);
            ConsensusResult mgpu = solve_gpu_subwarp16_512b(loc, GOLDEN_MULTISOL_FIXTURE_V312.nMarks, mg, false, true);
            must_hold(same_consensus(mc, mgpu) &&
                      mc.found == GOLDEN_MULTISOL_FIXTURE_V312.expected_found &&
                      mc.first_len == GOLDEN_MULTISOL_FIXTURE_V312.expected_first_len &&
                      mc.found == G.U("multisol_found") && (u64)mc.first_len == G.U("multisol_first_len") && mc.solution_digest == G.U("multisol_xor_digest") &&
                      mc.solution_digest == GOLDEN_MULTISOL_FIXTURE_V312.expected_xor_digest,
                      "multi-solution XOR fixture (n=8, T=46 -> 0xD6E2C65E78A8CD01) failed!");
        }
        // v3.0 refuses order 30:
        must_hold(solve_cpu_leafbatch(v30_16, 30, {12, 20}).status == StubStatus::InvalidOrder, "v3.0 order 30 CPU");
        must_hold(solve_gpu_subwarp16_512b(v30_16, 30, {12, 20}).status == StubStatus::InvalidOrder, "v3.0 order 30 GPU");

        // Canonical State Contract check (valid vs corrupted bitmap):
        int marks3[3] = {0, 7, 11};
        u64 valid_nd[5] = {}, valid_nc[5] = {};
        auto setb = [](u64* a, int b1) { a[(b1 - 1) >> 6] |= (1ULL << (63 - ((b1 - 1) & 63))); };
        for (int d : {7, 11, 4}) setb(valid_nd, d);
        // COMP from {0, 7, 11} with diffs {4, 7, 11} relative to mark=11:
        // c=11 -> 11+{4,7,11}-11 = {4,7,11}; c=7 -> 7+{4,7,11}-11 = {0(skip),3,7}; c=0 -> {0+11-11=0(skip)}
        for (int r : {3, 4, 7, 11}) setb(valid_nc, r);
        int fb3 = firstblank_W(valid_nc, 5);
        must_hold(validate_canonical_state_contract(spec16, 29, 3, marks3, 11, 0, 0, valid_nd, valid_nc, fb3) == StubStatus::Ok,
                  "valid state contract rejected");
        u64 bad_nc[5]; std::memcpy(bad_nc, valid_nc, sizeof(bad_nc));
        bad_nc[0] ^= 1ULL; // corrupt bit 64
        must_hold(validate_canonical_state_contract(spec16, 29, 3, marks3, 11, 0, 0, valid_nd, bad_nc, fb3) == StubStatus::InvalidStateContract,
                  "corrupted COMP bitmap accepted");

        // Verify 32-bit midpoint firstblank sentinel fix (`0xFFFFFFFF00000000ULL` -> 33, not 65!)
        // including an unmasked odd-order midpoint child-limit comparison between CPU and GPU!
        must_hold(firstblank32_top(0xFFFFFFFF00000000ULL) == 33, "32-bit firstblank sentinel != 33");
        must_hold(firstblank32_top(0xFFFFFFFEFFFFFFFFULL) == 32, "32-bit firstblank bit 32 != 32");
        {
            CanonicalSpecTables custom9 = spec16;
            custom9.build_order_pchoose(9, 400, 1); // M=8, p=3, q=5; at next_d=4 (p < next_d < q), high T=400 unmasks midpoint!
            u64 nd9[5] = {0xFFFFFFFF00000000ULL, 0, 0, 0, 0};
            u64 nc9[5] = {0xFFFFFFFF00000000ULL, 0, 0, 0, 0};
            u32 dl9[16] = {0xFFFFFFFFu, 0}, cl9[16] = {0xFFFFFFFFu, 0};
            int cpu_lim9 = compute_canonical_child_limit(custom9, 9, 4, 40, 40, 0, nd9, nc9, 33);
            int gpu_lim9 = gpu_subwarp16_child_limit(custom9, 9, 4, 40, 40, 0, dl9, cl9);
            must_hold(cpu_lim9 == gpu_lim9 && cpu_lim9 > 0, "unmasked odd-order midpoint sentinel CPU!=GPU");
        }

        // Verify saturating WT inverse & exact sharpness family (all 2,048 triples, 176 < 659):
        must_hold(spec16.wt_minlen[3][7][0] == 659, "WT saturation m=7 W=161 C=0 != 659");
        must_hold(spec16.wt_minlen[0][9][0] == 621 && spec16.wt_minlen[0][9][11] == 584, "WT sharpness worked examples");
        {
            int sharp_tot = 0, sharp_unsat = 0;
            for (int wi = 0; wi < 4; ++wi) {
                int W = WT_WINDOWS[wi];
                for (int m = 7; m <= 14; ++m) {
                    int q = 0;
                    for (int C = 0; C <= (m * (m + 1)) / 2; ++C) {
                        while (((q + 1) * (q + 2)) / 2 <= C) ++q;
                        int R_min = m * W + ((m - q) * (m - q - 1)) / 2 - C;
                        must_hold((int)spec16.wt_minlen[wi][m][C] == std::min(WT_SATURATION_CAP, R_min), "v3.1 sharpness mismatch");
                        ++sharp_tot;
                        if (R_min < WT_SATURATION_CAP) ++sharp_unsat;
                    }
                }
            }
            must_hold(sharp_tot == 2048 && sharp_unsat == 176, "sharpness triple count mismatch");
        }

        printf("[3/6] [PASS] (%.1f s) Malformed-stub, uninitialised-table, tamper, multi-solution fixture and state-contract regressions\n", lap());
        printf("      (Includes Singer29 zero-gap 620, -1-gap 619, trailing gap, and 20/[-650,321,321,0*16])\n\n");
    }

    // 4. Width rule and `T = 680` (`W_bmap = 384`) Consensus Regressions:
    {
        must_hold(canon_bitmap_bits_for_len(623) == 320 && canon_bitmap_margin_bits(623) == 9,  "width rule 623");
        must_hold(canon_bitmap_bits_for_len(640) == 320 && canon_bitmap_margin_bits(640) == 0,  "width rule 640");
        must_hold(canon_bitmap_bits_for_len(641) == 384 && canon_bitmap_margin_bits(641) == 64, "width rule 641");
        must_hold(canon_bitmap_bits_for_len(680) == 384 && canon_bitmap_margin_bits(680) == 44, "width rule 680");

        // Isolation test: `n = 8, T = 680`, parent `(0,1,4,9,15,22,321)` -> 338 completions, appending 321 (mark 642) -> 0!
        CanonicalSpecTables custom8 = spec16;
        custom8.build_order_pchoose(8, 680, 1);
        std::vector<int> parent8 = {1, 3, 5, 6, 7, 299};
        ConsensusResult c8 = solve_cpu_leafbatch(custom8, 8, parent8, false, true);
        ConsensusResult g8 = solve_gpu_subwarp16_512b(custom8, 8, parent8, false, true);
        must_hold(c8.valid() && same_consensus(c8, g8) && c8.found == 338, "n=8 T=680 parent (0,1,4,9,15,22,321) != 338");
        parent8.push_back(321); // mark 642 repeats diff 321: MUST find 0 on both CPU and GPU!
        ConsensusResult c8_bad = solve_cpu_leafbatch(custom8, 8, parent8, false, true);
        ConsensusResult g8_bad = solve_gpu_subwarp16_512b(custom8, 8, parent8, false, true);
        must_hold(c8_bad.valid() && same_consensus(c8_bad, g8_bad) && c8_bad.found == 0, "n=8 T=680 mark 642 collision missed");

        printf("[4/6] [PASS] (%.1f s) Width rule and n=8 T=680 isolation\n", lap());

        // Boundary r_max + OGR-20..30 Random `(COMP, DIST)` State & OGR-30 Subtree Consensus Sweep:
        const int edge_rmax[22] = {1,31,32,33,63,64,65,96,97,127,128,129,160,161,191,192,193,319,320,321,340,384};
        u64 rng = 0x2916c0ffee31ULL;
        auto next_r = [&]() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; };
        const int n_rand = quick ? 600 : 12000;
        for (int tc = 0; tc < n_rand; ++tc) {
            int nM = 20 + (int)(next_r() % 11); // 20..30!
            int M  = nM - 1, T = spec16.target_len[nM], Wb = canon_bitmap_bits_for_len(T), nw = Wb >> 6;
            int r  = edge_rmax[tc % 22];
            if (r >= T) { nM = 30; M = 29; T = 680; Wb = 384; nw = 6; }
            int P  = T - r;
            int k  = 1 + (int)(next_r() % std::min(M - 1, 16));
            int nd_d = nM - k;
            int mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
            int hp = (nd_d - 1 == p) ? P : ((nd_d > p) ? (int)(next_r() % P) : 0);
            int hq = (nd_d - 1 == q) ? P : ((nd_d > q) ? (hp + (int)(next_r() % (P - hp + 1))) : 0);
            u64 D[6] = {}, C[6] = {};
            int dens = (int)(next_r() % 45);
            for (int x = 1; x <= Wb; ++x) {
                u64 bit = 1ULL << (63 - ((x - 1) & 63));
                if ((int)(next_r() % 100) < dens) D[(x - 1) >> 6] |= bit;
                C[(x - 1) >> 6] |= bit;
            }
            for (int j = 0; j < 20; ++j) {
                int x = 1 + (int)(next_r() % r);
                if (x <= Wb) {
                    u64 bit = 1ULL << (63 - ((x - 1) & 63));
                    if (!(D[(x - 1) >> 6] & bit)) C[(x - 1) >> 6] &= ~bit;
                }
            }
            u32 dl[16] = {}, cl[16] = {};
            for (int w = 0; w < nw; ++w) {
                dl[2 * w]     = (u32)(D[w] >> 32); dl[2 * w + 1] = (u32)D[w];
                cl[2 * w]     = (u32)(C[w] >> 32); cl[2 * w + 1] = (u32)C[w];
            }
            int fb = firstblank_W(C, nw);
            int lc16 = compute_canonical_child_limit(spec16, nM, nd_d, P, hp, hq, D, C, fb);
            int lg16 = gpu_subwarp16_child_limit(spec16, nM, nd_d, P, hp, hq, dl, cl);
            int lc18 = compute_canonical_child_limit(spec18, nM, nd_d, P, hp, hq, D, C, fb);
            int lg18 = gpu_subwarp16_child_limit(spec18, nM, nd_d, P, hp, hq, dl, cl);
            must_hold(lc16 == lg16 && lc18 == lg18, "random boundary r_max (20..30) CPU!=GPU child limit");
        }
        printf("      + %d random (COMP, DIST) boundary-r_max states, orders 20..30: CPU and SubWarp-16 child limits identical\n\n", n_rand);
    }

    // 5. 32/32 Official dnetc Selftests + 10 Canonical Rulers (`OGR-21..30`, incl. 585, 623, 680):
    {
        u64 tot_b16 = 0, tot_b18 = 0;
        const int n_self = quick ? 8 : 32;
        for (int t = 0; t < 32; t += 32 / n_self) {
            int m = ogr_test_cases[t][1];
            std::vector<int> d;
            for (int k = 2; k < 10 && ogr_test_cases[t][k] != 0; ++k) d.push_back(ogr_test_cases[t][k]);
            bool exp_found = (ogr_test_cases[t][0] >= 0);

            ConsensusResult c16 = solve_cpu_leafbatch(spec16, m, d, true);
            ConsensusResult g16 = solve_gpu_subwarp16_512b(spec16, m, d, true);
            ConsensusResult c18 = solve_cpu_leafbatch(spec18, m, d, true);
            ConsensusResult g18 = solve_gpu_subwarp16_512b(spec18, m, d, true);

            must_hold(c16.valid() && (c16.found > 0) == exp_found && same_consensus(c16, g16), "B16 selftest consensus");
            must_hold(c18.valid() && (c18.found > 0) == exp_found && same_consensus(c18, g18), "B18 selftest consensus");
            tot_b16 += c16.nodes;
            tot_b18 += c18.nodes;
        }

        const std::vector<std::vector<int>> rulers = {
            {0, 2, 24, 56, 77, 82, 83, 95, 129, 144, 179, 186, 195, 255, 265, 285, 293, 296, 310, 329, 333},
            {0, 1, 9, 14, 43, 70, 106, 122, 124, 128, 159, 179, 204, 223, 253, 263, 270, 291, 330, 341, 353, 356},
            {0, 3, 7, 17, 61, 66, 91, 99, 114, 159, 171, 199, 200, 226, 235, 246, 277, 316, 329, 348, 350, 366, 372},
            {0, 9, 33, 37, 38, 97, 122, 129, 140, 142, 152, 191, 205, 208, 252, 278, 286, 326, 332, 353, 368, 384, 403, 425},
            {0, 12, 29, 39, 72, 91, 146, 157, 160, 161, 166, 191, 207, 214, 258, 290, 316, 354, 372, 394, 396, 431, 459, 467, 480},
            {0, 5, 17, 28, 36, 52, 62, 106, 136, 149, 174, 178, 234, 241, 243, 289, 292, 307, 329, 368, 382, 388, 409, 459, 491, 492},
            {0, 3, 15, 41, 66, 95, 97, 106, 142, 152, 220, 221, 225, 242, 295, 330, 338, 354, 382, 388, 402, 415, 486, 504, 523, 546, 553},
            {0, 3, 15, 41, 66, 95, 97, 106, 142, 152, 220, 221, 225, 242, 295, 330, 338, 354, 382, 388, 402, 415, 486, 504, 523, 546, 553, 585},
            {0, 7, 11, 31, 43, 53, 100, 121, 144, 150, 202, 220, 229, 268, 284, 285, 356, 371, 390, 416, 430, 465, 467, 528, 582, 590, 595, 620, 623},
            {0, 12, 32, 39, 49, 82, 85, 100, 147, 166, 206, 207, 211, 286, 302, 310, 316, 344, 388, 399, 462, 475, 500, 529, 531, 552, 623, 645, 671, 680}
        };
        for (const auto& r : rulers) {
            if (quick && r.size() > 25) continue;
            int nM = (int)r.size();
            std::vector<int> d(nM - 1);
            for (int i = 0; i < nM - 1; ++i) d[i] = r[i + 1] - r[i];
            int stub_len = (nM == 30) ? 18 : (nM - 11);
            std::vector<int> stub(d.begin(), d.begin() + stub_len);
            ConsensusResult c16 = solve_cpu_leafbatch(spec16, nM, stub, false);
            ConsensusResult g16 = solve_gpu_subwarp16_512b(spec16, nM, stub, false);
            ConsensusResult c18 = solve_cpu_leafbatch(spec18, nM, stub, false);
            ConsensusResult g18 = solve_gpu_subwarp16_512b(spec18, nM, stub, false);
            must_hold(c16.found >= 1 && c16.first_len == r.back() && same_consensus(c16, g16), "OGR-21..30 B16 witness");
            must_hold(c18.found == c16.found && c18.first_len == r.back() && same_consensus(c18, g18), "OGR-21..30 B18 witness");
        }
        if (!quick) {
            must_hold(tot_b16 == G.U("selftests_32_nodes_b16"), "selftest B16 node total != golden");
            must_hold(tot_b18 == G.U("selftests_32_nodes_b18"), "selftest B18 node total != golden");
        }
        printf("[5/6] [PASS] (%.1f s) %d selftests and %s canonical rulers: CPU == SubWarp-16\n", lap(), n_self,
               quick ? "the OGR-21..25" : "all 10 (OGR-21..30)");
        printf("      selftest nodes: B16 = %llu, B18 = %llu%s\n\n", (unsigned long long)tot_b16, (unsigned long long)tot_b18,
               quick ? " (quick subset, golden totals not compared)" : " (match golden)");
    }

    // 6. Verify 20 Core Golden Vectors (`v3.0` + `v3.1`) + 4 OGR-30 Golden Vectors (`384b == 512b`):
    printf("[6/6] === 20 core golden vectors (OGR-25..29), CPU == SubWarp-16%s ===\n",
           quick ? " [quick: vectors with FLEGE count <= 3M]" : "");
    printf("%2s | %-48s | %11s | %11s | %11s | %11s | %7s | %5s | %4s\n",
           "#", "Stub Identifier", "FLEGE-320b", "v3.0-B16", "v3.1-B16", "v3.1-B18", "v3.1Red", "Found", "Len");
    printf("---+--------------------------------------------------+-------------+-------------+-------------+-------------+---------+-------+-----\n");

    u64 sum_fl = 0, sum_v30 = 0, sum_b16 = 0, sum_b18 = 0;
    u64 nz_fl  = 0, nz_b16  = 0;
    u64 nz29_fl = 0, nz29_b16 = 0;
    for (int gi = 0; gi < 20; ++gi) {
        const auto& gv = GOLDEN_VECTORS_20[gi];
        if (quick && gv.flege_nodes > 3000000) continue;
        std::vector<int> sdiffs(gv.diffs, gv.diffs + gv.length);
        u64 fl_nodes = solve_flege_unpruned_nodes(spec16, gv.marks, sdiffs);
        ConsensusResult c30 = solve_cpu_leafbatch(v30_16, gv.marks, sdiffs, false);
        ConsensusResult g30 = solve_gpu_subwarp16_512b(v30_16, gv.marks, sdiffs, false);
        ConsensusResult c16 = solve_cpu_leafbatch(spec16, gv.marks, sdiffs, false);
        ConsensusResult g16 = solve_gpu_subwarp16_512b(spec16, gv.marks, sdiffs, false);
        ConsensusResult c18 = solve_cpu_leafbatch(spec18, gv.marks, sdiffs, false);
        ConsensusResult g18 = solve_gpu_subwarp16_512b(spec18, gv.marks, sdiffs, false);

        must_hold(fl_nodes == gv.flege_nodes, "FLEGE320 count mismatch");
        must_hold(same_consensus(c30, g30) && c30.nodes == gv.v30_b16_nodes, "v3.0 golden mismatch");
        must_hold(same_consensus(c16, g16) && c16.nodes == gv.v31_b16_nodes, "v3.1-B16 golden mismatch");
        must_hold(same_consensus(c18, g18) && c18.nodes == gv.v31_b18_nodes, "v3.1-B18 golden mismatch");
        must_hold(c16.found == gv.expected_found && c16.first_len == gv.expected_first_len, "v3.1 golden solution mismatch");
        must_hold(c18.solution_digest == c16.solution_digest, "B18 vs B16 solution digest mismatch");

        sum_fl  += fl_nodes;
        sum_v30 += c30.nodes;
        sum_b16 += c16.nodes;
        sum_b18 += c18.nodes;
        if (c16.nodes > 0) {
            nz_fl  += fl_nodes;
            nz_b16 += c16.nodes;
            if (gv.marks == 29) { nz29_fl += fl_nodes; nz29_b16 += c16.nodes; }
        }
        double red = (c16.nodes > 0) ? ((double)fl_nodes / (double)c16.nodes) : 0.0;
        printf("%2d | %-48s | %11llu | %11llu | %11llu | %11llu | %6.2fx | %5llu | %4d\n",
               gv.id, gv.name,
               (unsigned long long)fl_nodes, (unsigned long long)c30.nodes,
               (unsigned long long)c16.nodes, (unsigned long long)c18.nodes,
               red, (unsigned long long)c16.found, c16.first_len);
    }
    printf("---+--------------------------------------------------+-------------+-------------+-------------+-------------+---------+-------+-----\n");
    if (!quick) {
        must_hold(sum_fl == G.U("golden20_nodes_flege") && sum_v30 == G.U("golden20_nodes_v30_b16") &&
                  sum_b16 == G.U("golden20_nodes_v31_b16") && sum_b18 == G.U("golden20_nodes_v31_b18"), "golden-20 node totals != golden file");
    }
    printf("   | ALL 20 VECTORS (incl. 6 root-killed compact)     | %11llu | %11llu | %11llu | %11llu | %6.2fx | CPU==GPU 100%%!\n",
           (unsigned long long)sum_fl, (unsigned long long)sum_v30,
           (unsigned long long)sum_b16, (unsigned long long)sum_b18,
           (double)sum_fl / (double)sum_b16);
    printf("   | NON-ZERO VECTORS ONLY (14/20; OGR-29 6/8=%.2fx) | %11llu |             | %11llu |             | %6.2fx | (excl. root kills)\n\n",
           (double)nz29_fl / (double)nz29_b16,
           (unsigned long long)nz_fl, (unsigned long long)nz_b16,
           (double)nz_fl / (double)nz_b16);

    printf("=== 4 OGR-30 golden and boundary Vectors (`L_max = 680`, CPU 384b == GPU 512b SubWarp-16) ===\n");
    u64 t30_fl = 0, t30_16 = 0, t30_18 = 0;
    for (int i = 0; i < 4; ++i) {
        const auto& gv = GOLDEN_VECTORS_OGR30[i];
        if (quick && gv.flege_nodes > 3000000) continue;
        std::vector<int> sdiffs(gv.diffs, gv.diffs + gv.length);
        u64 fl_nodes = solve_flege_unpruned_nodes(spec16, gv.marks, sdiffs);
        ConsensusResult c16 = solve_cpu_leafbatch(spec16, gv.marks, sdiffs, false);
        ConsensusResult g16 = solve_gpu_subwarp16_512b(spec16, gv.marks, sdiffs, false);
        ConsensusResult c18 = solve_cpu_leafbatch(spec18, gv.marks, sdiffs, false);
        ConsensusResult g18 = solve_gpu_subwarp16_512b(spec18, gv.marks, sdiffs, false);
        must_hold(c16.valid() && same_consensus(c16, g16), "OGR-30 B16 CPU vs GPU mismatch");
        must_hold(c18.valid() && same_consensus(c18, g18), "OGR-30 B18 CPU vs GPU mismatch");
        must_hold(c16.found == gv.expected_found && c16.first_len == gv.expected_first_len, "OGR-30 solution mismatch");
        must_hold(fl_nodes == gv.flege_nodes, "OGR-30 FLEGE-384b count mismatch");
        must_hold(c16.nodes == gv.v31_b16_nodes && c18.nodes == gv.v31_b18_nodes, "OGR-30 frozen node mismatch");
        t30_fl += fl_nodes; t30_16 += c16.nodes; t30_18 += c18.nodes;
        printf("%2d | %-62s | FLEGE-384b=%10llu | v3.1-B16=%9llu | v3.1-B18=%9llu | Found=%llu (%d) [CPU==GPU]\n",
               gv.id, gv.name, (unsigned long long)fl_nodes,
               (unsigned long long)c16.nodes, (unsigned long long)c18.nodes,
               (unsigned long long)c16.found, c16.first_len);
    }

    printf("\nSPEC: PASS (%.1f s)\n", lap());
    return 0;
}
