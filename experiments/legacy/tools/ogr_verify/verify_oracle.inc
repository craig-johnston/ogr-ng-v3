// Independent soundness oracle for the v3.1 WT (window-triangle) tables, m = 7..14.
// Uses a pure-integer Golomb oracle (no choose16/pchoose/WT dependencies inside the oracle) and checks:
//   1. The v3.1 WT tables load and match the frozen CRC.
//   2. Exhaustive integer Golomb enumeration (m = 2..10) plus contiguous sub-rulers of the OGR-21..30
//      optimal rulers and Singer PG(2, p) difference sets: no ruler may be rejected by any WT window.
//   3. Constrained (COMP, DIST) instances (random + boundary + planted valid completions, k = 7..14,
//      r_max <= 384): the WT limit must never fall below the exact maximum first landing (zero false prunes).
//   4. The exact-sharpness family (all 2,048 low-energy triples, 176 below the 659 cap).
// Included by ogr_verify.cpp (subcommand `oracle`).

static void check_or_die(bool cond, const char* msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        std::exit(1);
    }
}

// Verify a concrete Golomb ruler's pairwise differences & check all 4 WT windows:
static void verify_ruler_against_wt(const CanonicalSpecTables& t, const int* marks, int m, u64& checked_rulers) {
    int R = marks[m] - marks[0];
    bool seen[1024] = {};
    u32 E[4] = {};
    for (int a = 0; a < m; ++a) {
        check_or_die(marks[a + 1] > marks[a], "non-increasing marks");
        for (int b = a + 1; b <= m; ++b) {
            int d = marks[b] - marks[a];
            check_or_die(d > 0 && d < 1024 && !seen[d], "invalid Golomb ruler in oracle test");
            seen[d] = true;
            for (int wi = 0; wi < 4; ++wi) {
                int W = WT_WINDOWS[wi];
                if (d < W) E[wi] += (u32)(W - d);
            }
        }
    }
    if (m >= 2 && m <= 28) {
        for (int wi = 0; wi < 4; ++wi) {
            check_or_die(E[wi] <= (u32)WT_MAXC[wi], "energy exceeded WT_MAXC");
            u16 lb = t.wt_minlen[wi][m][E[wi]];
            if ((int)lb > R) {
                fprintf(stderr, "FALSE LOWER BOUND at wi=%d (W=%d) m=%d C=%u: table=%u > actual R=%d!\n",
                        wi, WT_WINDOWS[wi], m, E[wi], (unsigned)lb, R);
                std::exit(1);
            }
        }
    }
    ++checked_rulers;
}

// Pure-integer unconstrained Golomb enumerator (no choose16, no pchoose, no bitmaps):
static void enum_pure_golomb(
    const CanonicalSpecTables& t, int m, int cap, u64& checked_rulers)
{
    static const int trivial_min_rem[16] = {0,1,3,6,11,17,25,34,44,55,72,85,106,127,151,177};
    int x[16] = {0};
    bool used[256] = {};

    auto dfs = [&](auto& self, int i) -> void {
        int hi = cap - trivial_min_rem[m - i];
        if (i == 1) hi = std::min(hi, (cap - 1) / 2); // first gap <= last gap only if tie-broken at leaf
        for (int pos = x[i - 1] + 1; pos <= hi; ++pos) {
            // If i == 1, don't cut off asymmetric rulers whose first gap > last gap; wait:
            // E_W(Y) == E_W(reflect(Y)) identically because reflection preserves all pairwise differences!
            // Still, only break symmetry at leaf `x[1] < pos - x[m-1]` so 100% of mirror pairs are covered!
            int ok_j = 0;
            while (ok_j < i && !used[pos - x[ok_j]]) ++ok_j;
            if (ok_j < i) continue;
            x[i] = pos;
            if (i == m) {
                if (x[1] < pos - x[m - 1]) {
                    verify_ruler_against_wt(t, x, m, checked_rulers);
                }
                continue;
            }
            for (int j = 0; j < i; ++j) used[pos - x[j]] = true;
            self(self, i + 1);
            for (int j = 0; j < i; ++j) used[pos - x[j]] = false;
        }
    };
    // Run without i==1 cap so every ruler with x[1] < s_m is visited:
    auto dfs_all = [&](auto& self, int i) -> void {
        int hi = cap - trivial_min_rem[m - i];
        for (int pos = x[i - 1] + 1; pos <= hi; ++pos) {
            int ok_j = 0;
            while (ok_j < i && !used[pos - x[ok_j]]) ++ok_j;
            if (ok_j < i) continue;
            x[i] = pos;
            if (i == m) {
                if (x[1] < pos - x[m - 1]) {
                    verify_ruler_against_wt(t, x, m, checked_rulers);
                }
                continue;
            }
            for (int j = 0; j < i; ++j) used[pos - x[j]] = true;
            self(self, i + 1);
            for (int j = 0; j < i; ++j) used[pos - x[j]] = false;
        }
    };
    (void)dfs;
    dfs_all(dfs_all, 1);
}

// Generate cyclic Singer difference sets in PG(2, p) for prime p (v = p^2 + p + 1)
static std::vector<int> build_singer_prime_ds(int p) {
    const int v = p * p + p + 1;
    // Find irreducible/primitive cubic over GF(p): x^3 + c1*x + c0
    for (int c1 = 0; c1 < p; ++c1) {
        for (int c0 = 1; c0 < p; ++c0) {
            // Companion matrix / LFSR period check:
            int a0 = 1, a1 = 0, a2 = 0;
            std::vector<int> trace0;
            int step = 0;
            bool ok = true;
            for (; step < p * p * p - 1; ++step) {
                if (step > 0 && a0 == 1 && a1 == 0 && a2 == 0) { ok = false; break; }
                if (a2 == 0 && step < v * (p - 1)) {
                    // Check projective point representative in 0..v-1:
                    if (step < v) trace0.push_back(step);
                }
                // Multiply (a0 + a1*x + a2*x^2) by x mod (x^3 + c1*x + c0): x^3 = -c1*x - c0
                int na0 = (p - (a2 * c0) % p) % p;
                int na1 = (a0 + p - (a2 * c1) % p) % p;
                int na2 = a1;
                a0 = na0; a1 = na1; a2 = na2;
            }
            if (ok && (int)trace0.size() == p + 1) {
                // Verify cyclic difference set mod v:
                std::vector<int> cnt(v, 0);
                bool ds_ok = true;
                for (int x : trace0) for (int y : trace0) if (x != y) {
                    int d = (x - y + v) % v;
                    if (++cnt[d] > 1) ds_ok = false;
                }
                if (ds_ok) return trace0;
            }
        }
    }
    return {};
}

// Standalone pure-integer constrained-Golomb oracle: returns max valid y_1 in [1, R] (0 if infeasible)
static int exact_constrained_max_y1(
    int k, int R, const bool forb_dist[512], const bool forb_pos[512])
{
    int y[24] = {0};
    bool used[512] = {};

    auto can_extend = [&](auto& self, int idx) -> bool {
        if (idx > k) return true;
        int hi = R - (k - idx);
        for (int pos = y[idx - 1] + 1; pos <= hi; ++pos) {
            if (forb_pos[pos]) continue;
            bool ok = true;
            for (int j = 0; j < idx; ++j) {
                int d = pos - y[j];
                if (forb_dist[d] || used[d]) { ok = false; break; }
            }
            if (!ok) continue;
            y[idx] = pos;
            for (int j = 0; j < idx; ++j) used[pos - y[j]] = true;
            if (self(self, idx + 1)) {
                for (int j = 0; j < idx; ++j) used[pos - y[j]] = false;
                return true;
            }
            for (int j = 0; j < idx; ++j) used[pos - y[j]] = false;
        }
        return false;
    };

    for (int y1 = R - (k - 1); y1 >= 1; --y1) {
        if (forb_pos[y1] || forb_dist[y1]) continue;
        y[1] = y1;
        used[y1] = true;
        bool ok = can_extend(can_extend, 2);
        used[y1] = false;
        if (ok) return y1;
    }
    return 0;
}

static int run_oracle(bool quick) {
    printf("=== WT soundness oracle (%s) ===\n", quick ? "quick" : "full");

    CanonicalSpecTables spec;
    bool cached = false;
    if (!vtab::load_v31(spec, 16, nullptr, &cached)) return 2;
    printf("      (v3.1 B16 tables %s)\n", cached ? "loaded from the verified cache" : "derived from the seed");
    check_or_die(spec.crc32_wt_minlen == EXPECTED_V31_CRC32_WT_MINLEN, "v3.1 WT CRC mismatch");
    printf("[1/4] v3.1 WT tables loaded, CRC32 0x%08X\n", spec.crc32_wt_minlen);

    // 2. Exhaustive pure-integer Golomb rulers (m = 2..10) + known/Singer subrulers (m = 2..28):
    u64 checked_rulers = 0;
    const int caps[11] = {0, 0, 40, 45, 50, 54, 58, 56, 61, 69, 81};
    const int m_max = quick ? 8 : 10;
    for (int m = 2; m <= m_max; ++m) {
        u64 before = checked_rulers;
        enum_pure_golomb(spec, m, caps[m], checked_rulers);
        printf("      m=%2d cap=%2d: %llu pure-integer rulers verified (0 violations)\n",
               m, caps[m], (unsigned long long)(checked_rulers - before));
    }

    // Known optimal & Singer PG(2, p) sub-rulers across m = 2..28:
    const std::vector<std::vector<int>> ref_rulers = {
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
    for (const auto& r : ref_rulers) {
        int n = (int)r.size();
        for (int a = 0; a < n; ++a)
            for (int b = a + 2; b < n && (b - a) <= 28; ++b)
                verify_ruler_against_wt(spec, &r[a], b - a, checked_rulers);
    }
    const std::vector<int> primes = quick ? std::vector<int>{11, 13} : std::vector<int>{11, 13, 17, 19, 23, 29};
    for (int p : primes) {
        auto ds = build_singer_prime_ds(p);
        check_or_die(!ds.empty(), "Singer generator failed");
        int v = p * p + p + 1;
        for (int mult = 1; mult < std::min(v, 40); ++mult) {
            if (std::gcd(mult, v) != 1) continue;
            std::vector<int> sc = ds;
            for (int& x : sc) x = (x * mult) % v;
            std::sort(sc.begin(), sc.end());
            for (int rot = 0; rot < p + 1; ++rot) {
                std::vector<int> lin(p + 1);
                for (int j = 0; j <= p; ++j) lin[j] = (sc[(rot + j) % (p + 1)] - sc[rot] + v) % v;
                for (int a = 0; a < p + 1; ++a)
                    for (int b = a + 2; b <= p && (b - a) <= 28; ++b)
                        if (lin[b] - lin[a] < 1024)
                            verify_ruler_against_wt(spec, &lin[a], b - a, checked_rulers);
            }
        }
    }
    printf("[2/4] Verified %llu unconstrained + projective Golomb rulers across all 4 WT windows (0 violations)!\n",
           (unsigned long long)checked_rulers);

    // 3. 25,000 Constrained (COMP, DIST) Exact First-Landing & Feasibility Oracle Trials:
    u64 seed = 0x517cc1b727220a95ULL;
    auto next_u64 = [&]() -> u64 {
        seed ^= seed >> 12; seed ^= seed << 25; seed ^= seed >> 27;
        return seed * 0x2545F4914F6CDD1DULL;
    };

    const int boundary_R[12] = {40, 64, 65, 96, 97, 128, 129, 160, 161, 192, 320, 384};
    int feasible_cnt = 0, planted_cnt = 0, killed_cnt = 0, tightened_cnt = 0;

    const int n_trials = quick ? 2000 : 25000;
    for (int tc = 0; tc < n_trials; ++tc) {
        bool forb_d[512] = {}, forb_c[512] = {};
        int k = 7 + (int)(next_u64() % 8); // k in 7..14 (exact upgraded rows!)
        int R = 0;

        if (tc % 3 == 0) {
            // Planted valid sub-ruler from ref_rulers + random extra forbidden differences/positions:
            const auto& base = ref_rulers[next_u64() % ref_rulers.size()];
            int s = (int)(next_u64() % (base.size() - k));
            R = base[s + k] - base[s] + (int)(next_u64() % 8);
            if (R > 384) R = 384;
            if (R < base[s + k] - base[s]) { --tc; continue; }

            bool req_d[512] = {}, req_c[512] = {};
            for (int j = 1; j <= k; ++j) {
                int yj = base[s + j] - base[s];
                req_c[yj] = true;
                for (int i = 0; i < j; ++i) {
                    int yi = (i == 0) ? 0 : (base[s + i] - base[s]);
                    req_d[yj - yi] = true;
                }
            }
            int d_prob = 20 + (int)(next_u64() % 55);
            for (int x = 1; x <= R; ++x) {
                if (!req_d[x] && (int)(next_u64() % 100) < d_prob) forb_d[x] = true;
                forb_c[x] = true;
                if (req_c[x]) forb_c[x] = false;
            }
            int extra_slots = 4 + (int)(next_u64() % 8);
            for (int j = 0; j < extra_slots; ++j) {
                int pos = 1 + (int)(next_u64() % R);
                if (!forb_d[pos]) forb_c[pos] = false;
            }
            ++planted_cnt;
        } else {
            // Random sparse-slot / boundary-R stress test:
            R = (tc % 5 == 0) ? boundary_R[tc % 12] : (36 + (int)(next_u64() % 140));
            if (R > 220 && k > 10) k = 7 + (int)(next_u64() % 4); // keep exact DFS fast
            int d_prob = 15 + (int)(next_u64() % 50);
            for (int x = 1; x <= R; ++x) {
                forb_d[x] = ((int)(next_u64() % 100) < d_prob);
                forb_c[x] = true;
            }
            int n_open = k + (int)(next_u64() % 11);
            for (int j = 0; j < n_open; ++j) {
                int pos = 1 + (int)(next_u64() % R);
                if (!forb_d[pos]) forb_c[pos] = false;
            }
        }

        int hk = 0;
        for (int x = R; x >= 1; --x) if (!forb_c[x]) { hk = x; break; }
        int exact_y1 = (hk > 0) ? exact_constrained_max_y1(k, hk, forb_d, forb_c) : 0;
        if (exact_y1 > 0) ++feasible_cnt;

        // Evaluate all 4 WT windows directly against `hk` (matching Rule (e)):
        int wt_lim_y1 = hk;
        bool wt_killed = (hk == 0);
        const int interior = (k * (k - 1)) / 2;
        for (int wi = 0; wi < 4 && !wt_killed; ++wi) {
            int W = WT_WINDOWS[wi];
            u32 cnt = 0, raw = 0;
            int zW = 0;
            for (int d = 1; d < W && d <= hk; ++d) {
                if (!forb_d[d]) { ++cnt; raw += (u32)(W - d); }
                if (!forb_c[d]) ++zW;
            }
            auto cap_c = [](u32 r, u32 c, int mp) -> u32 {
                if ((int)c <= mp) return r;
                u32 drop = c - (u32)mp;
                u32 md = (drop * (drop + 1u)) >> 1;
                return (r > md) ? (r - md) : 0u;
            };
            u32 ck   = cap_c(raw, cnt, interior + std::min(k, zW));
            u32 ckm1 = cap_c(raw, cnt, interior);
            int etk   = (ck   < spec.wt_cut[wi][k])     ? (int)spec.wt_minlen[wi][k][ck]       : PROVEN_OGR_LB[k];
            int etkm1 = (ckm1 < spec.wt_cut[wi][k - 1]) ? (int)spec.wt_minlen[wi][k - 1][ckm1] : PROVEN_OGR_LB[k - 1];
            if (etk > hk) { wt_killed = true; break; }
            wt_lim_y1 = std::min(wt_lim_y1, hk - etkm1);
        }

        if (wt_killed) ++killed_cnt;
        else if (wt_lim_y1 < hk) ++tightened_cnt;

        if (exact_y1 > 0) {
            if (wt_killed || wt_lim_y1 < exact_y1) {
                fprintf(stderr, "FALSE PRUNE on tc=%d k=%d R=%d hk=%d: exact_y1=%d wt_killed=%d wt_lim=%d!\n",
                        tc, k, R, hk, exact_y1, (int)wt_killed, wt_lim_y1);
                std::exit(1);
            }
        }
    }

    printf("[3/4] Verified %d constrained (COMP, DIST) instances: feasible=%d (planted=%d), WT_killed=%d, WT_tightened=%d, FALSE_PRUNES=0!\n",
           n_trials, feasible_cnt, planted_cnt, killed_cnt, tightened_cnt);

    // 4. Verify Exact Minimum-Span Sharpness Theorem across all 2,048 low-energy triples:
    //    For W in {65,97,129,161}, 7 <= m <= 14, 0 <= C <= m*(m+1)/2:
    //      q = max{j : j*(j+1)/2 <= C}, R_min = m*W + (m-q)*(m-q-1)/2 - C.
    int total_triples = 0, unsat_triples = 0;
    for (int wi = 0; wi < 4; ++wi) {
        int W = WT_WINDOWS[wi];
        for (int m = 7; m <= 14; ++m) {
            int max_low_C = (m * (m + 1)) / 2;
            int q = 0;
            for (int C = 0; C <= max_low_C; ++C) {
                while (((q + 1) * (q + 2)) / 2 <= C) ++q;
                int r = C - (q * (q + 1)) / 2;
                int R_min = m * W + ((m - q) * (m - q - 1)) / 2 - C;

                // Construct explicit witness gaps: W-q .. W-q+m-1, minus 1 on first r gaps
                int y_wit[16] = {0};
                for (int i = 1; i <= m; ++i) {
                    int g = (W - q + i - 1) - ((i <= r) ? 1 : 0);
                    y_wit[i] = y_wit[i - 1] + g;
                }
                check_or_die(y_wit[m] == R_min, "sharpness witness span != R_min");

                // Independently check Golomb distinctness & exact window energy == C:
                bool used_diff[4096] = {};
                int E_actual = 0;
                for (int a = 0; a < m; ++a) {
                    for (int b = a + 1; b <= m; ++b) {
                        int d = y_wit[b] - y_wit[a];
                        check_or_die(d > 0 && d < 4096 && !used_diff[d], "sharpness witness repeated difference");
                        used_diff[d] = true;
                        if (d < W) E_actual += (W - d);
                    }
                }
                check_or_die(E_actual == C, "sharpness witness energy != C");
                check_or_die((int)spec.wt_minlen[wi][m][C] == std::min(WT_SATURATION_CAP, R_min),
                             "wt_minlen != min(659, R_min) on sharpness family");
                ++total_triples;
                if (R_min < WT_SATURATION_CAP) ++unsat_triples;
            }
        }
    }
    check_or_die(total_triples == 2048 && unsat_triples == 176, "unexpected sharpness triple counts");
    check_or_die(spec.wt_minlen[0][9][11] == 584 && spec.wt_minlen[0][9][0] == 621, "worked example mismatch");
    printf("[4/4] Verified Exact Sharpness Theorem across all %d triples (%d strictly < 659; m=9,W=65,C=11 -> 584)!\n",
           total_triples, unsat_triples);
    printf("ORACLE: PASS (zero false prunes; tables sharp on the low-energy family)\n");
    return 0;
}
