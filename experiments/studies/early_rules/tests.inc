// Soundness tests and micro-benchmark for the cover rules (included into colab.cpp before main).
static bool has_indep(const std::vector<int>& cand, int k, const bool* D) {
    if (k == 0) return true;
    if ((int)cand.size() < k) return false;
    for (size_t i = 0; i + k <= cand.size(); ++i) {
        std::vector<int> nc;
        for (size_t j = i + 1; j < cand.size(); ++j) if (!D[cand[j] - cand[i]]) nc.push_back(cand[j]);
        if (has_indep(nc, k - 1, D)) return true;
    }
    return false;
}

// Lemma test on random states: a rejection implies no independent k-set; a limit M implies none above it.
static void lemma_random(u64 iters) {
    u64 rng = 0x9e3779b97f4a7c15ULL;
    auto next = [&]() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; };
    u64 rejected[8]{}, narrowed[8]{}, total[8]{}, dead[8]{};
    for (u64 it = 0; it < iters; ++it) {
        int h = 12 + (int)(next() % 60), k = 2 + (int)(next() % 7);
        int dd = 25 + (int)(next() % 60), pd = 8 + (int)(next() % 30);
        bool D[260]{};
        u64 d[2]{}, c[2]{};
        for (int t = 1; t <= 128; ++t) if ((int)(next() % 100) < dd) { D[t] = true; d[(t - 1) >> 6] |= 1ULL << (63 - ((t - 1) & 63)); }
        std::vector<int> pool;
        c[0] = c[1] = ~0ULL;
        for (int o = 1; o <= h; ++o) if ((int)(next() % 100) < pd) { pool.push_back(o); c[(o - 1) >> 6] &= ~(1ULL << (63 - ((o - 1) & 63))); }
        bool ex = has_indep(pool, k, D);
        for (int mode = 1; mode <= 5; ++mode) {
            RuleCfg cfg; cfg.mode[k] = mode; cfg.zmax = 1000; cfg.trig = (int)(it % 3);
            RuleStats st; int lim = 1000;
            bool alive = apply_rule<2, false>(cfg, st, k, h, 0, lim, d, c);
            ++total[mode];
            dead[mode] += !ex;
            if (!alive) { ++rejected[mode]; check(!ex, "lemma: rejected a state with a completion, mode " + std::to_string(mode)); continue; }
            if (lim < 1000) {
                ++narrowed[mode];
                std::vector<int> above;
                for (int o : pool) if (o > lim) above.push_back(o);
                check(!has_indep(above, k, D), "lemma: limit excludes a completion, mode " + std::to_string(mode));
            }
        }
    }
    for (int m = 1; m <= 5; ++m)
        printf("lemma mode %d: %llu states (%llu truly dead), rejected %llu, limit narrowed %llu, no violation\n", m, total[m], dead[m], rejected[m], narrowed[m]);
}

struct RuleWitness {
    int tested = 0, states = 0;
    void ruler(const std::vector<int>& x) {
        ++tested;
        bool used[769]{};
        int n = (int)x.size();
        for (int p = 0; p < n; ++p) {
            for (int j = 0; j < p; ++j) used[x[p] - x[j]] = true;
            int k = n - p - 1, h = x.back() - x[p];
            if (k < 2 || h > 384) continue;
            u64 d[6]{}, c[6]{};
            for (int t = 1; t <= x.back(); ++t) if (used[t]) {
                if (t <= 384) d[(t - 1) / 64] |= 1ULL << (63 - (t - 1) % 64);
                for (int i = 0; i <= p; ++i) {
                    int s = x[i] + t - x[p];
                    if (s > 0 && s <= h) c[(s - 1) / 64] |= 1ULL << (63 - (s - 1) % 64);
                }
            }
            for (int mode = 1; mode <= 5; ++mode) {
                RuleCfg cfg; cfg.mode[k] = mode; cfg.zmax = 1000; cfg.trig = mode == 5 ? 2 : 0;
                RuleStats st; int lim = 769;
                bool alive = apply_rule<6, false>(cfg, st, k, h, 0, lim, d, c);
                check(alive && lim >= x[p + 1] - x[p], "rule lost witness, mode " + std::to_string(mode) + " n=" + std::to_string(n));
            }
            ++states;
        }
    }
};
static void witnesses(bool corpus) {
    RuleWitness w;
    auto both = [&](std::vector<int> x) {
        w.ruler(x);
        std::reverse(x.begin(), x.end());
        int L = x.front();
        for (int& a : x) a = L - a;
        w.ruler(x);
    };
    auto file = [&](std::string path) {
        std::ifstream in(path);
        check(in.good(), path);
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream row(line);
            std::vector<int> x;
            for (int a; row >> a;) x.push_back(a);
            both(x);
        }
    };
    if (corpus) for (int n = 8; n <= 16; ++n) file(old + std::string("math_poc/review_audit/rulers_") + std::to_string(n) + "_15.txt");
    else {
        both({0});
        file(old + std::string("novel_poc/data/optimal_rulers.txt"));
        for (auto x : rulers) both(x);
    }
    printf("witnesses %s: %d orientations, %d prefix states x 5 modes, no loss\n", corpus ? "corpus" : "optimal+29/30", w.tested, w.states);
}

static void reference_arms(int n, const std::vector<int>& gaps, const GoldenConsensusVector* target = nullptr) {
    auto ref = solve_cpu_leafbatch(engine.spec(), n, gaps, false, n < 20);
    check(ref.valid(), "reference input");
    if (target) check(ref.found == target->expected_found && ref.first_len == target->expected_first_len && ref.nodes == target->v31_b16_nodes, "frozen golden");
    printf("ref %d %d %d %llu", n, (int)gaps.size(), target ? target->id : 0, ref.found);
    for (int ai = 0; ai < (int)arms.size(); ++ai) {
        auto r = solve_arm<false>(ai, n, gaps);
        check(same(ref, r, n), "reference mismatch arm " + arms[ai].name);
        if (arms[ai].kind == 0) check(ref.nodes == r.nodes, "v31 nodes");
        printf(" %llu", r.nodes);
    }
    printf("\n");
}

static void verify_rules() {
    lemma_random(200000);
    witnesses(false);
    witnesses(true);
    puts("reference comparisons (columns: arms in command-line order, nodes)");
    for (int n = 4; n <= 13; ++n) {
        custom(n, DEFAULT_TARGET_LEN[n - 1]);
        reference_arms(n, {});
        if (n <= 11) { custom(n, DEFAULT_TARGET_LEN[n - 1] + 4); reference_arms(n, {}); }
    }
    for (auto x : rulers) {
        int n = (int)x.size(), s = n - 9;
        std::vector<int> g;
        for (int i = 1; i <= s; ++i) g.push_back(x[i] - x[i - 1]);
        reference_arms(n, g);
    }
    auto golden = [](const auto& a) { for (const auto& t : a) reference_arms(t.marks, {t.diffs, t.diffs + t.length}, &t); };
    golden(GOLDEN_VECTORS_20);
    golden(GOLDEN_VECTORS_OGR30);
    puts("PASS rules");
}

// Micro-benchmark: record post-gate inputs from the swap tree (like lab 'micro'), then time each rule alone.
struct RuleInputs : Priced<true> {
    struct Item { u64 d[6], c[6]; int words, k, m, h; };
    std::vector<Item> items;
    unsigned tick = 0, every = 53;
    template<int W>
    bool gate(const CanonicalSpecTables& spec, int n, int dep, int m, int, int, int&, const u64* d, const u64* c,
              u64, u64, u64, u64, u64, u64, u64) {
        int k = n - 1 - dep, q = n - 1 - (n - 2) / 2;
        int h = spec.target_len[n] - m;
        if (k < 3 || k > 17 || h > 64 * W || (++tick % every)) return true;
        Item z{};
        z.words = W; z.k = k; z.m = m; z.h = h;
        for (int i = 0; i < W; ++i) { z.d[i] = d[i]; z.c[i] = c[i]; }
        items.push_back(z);
        return true;
    }
};
template<int W> static bool call_rule(const RuleCfg& cfg, RuleStats& st, const RuleInputs::Item& z, int& lim) {
    return apply_rule<W, false>(cfg, st, z.k, z.h, z.m, lim, z.d, z.c);
}
static void run_rule_bench(int argc, char** argv) {  // bench n seed pool tag draws reps rule...
    int n = atoi(argv[2]);
    u64 seed = parse_seed(argv[3]);
    auto P = load_panel(n, seed, atoi(argv[4]), argv[5], atoi(argv[6]));
    int reps = atoi(argv[7]);
    RuleInputs in;
    for (auto& w : P.jobs) run(in, n, w.diffs);
    printf("recorded %zu states\n", in.items.size());
    for (int ai = 8; ai < argc; ++ai) {
        Arm a = parse_arm(std::string("swap+") + argv[ai]);
        std::vector<double> t;
        u64 score = 0;
        int cnt = 0;
        for (int pass = -1; pass < reps; ++pass) {
            RuleStats st;
            auto t0 = Clock::now();
            cnt = 0;
            for (auto& z : in.items) {
                if (!a.cfg.mode[z.k]) continue;
                int lim = z.m + 769;
                bool r;
                switch (z.words) {
                case 2: r = call_rule<2>(a.cfg, st, z, lim); break;
                case 3: r = call_rule<3>(a.cfg, st, z, lim); break;
                case 5: r = call_rule<5>(a.cfg, st, z, lim); break;
                default: r = call_rule<6>(a.cfg, st, z, lim); break;
                }
                score += r ? (u64)(lim - z.m) : 0; ++cnt;
            }
            if (pass >= 0) t.push_back(std::chrono::duration<double, std::nano>(Clock::now() - t0).count() / cnt);
        }
        std::sort(t.begin(), t.end());
        printf("%-28s calls %d ns/call median %.2f [%.2f,%.2f] checksum %llu\n", argv[ai], cnt, t[t.size() / 2], t.front(), t.back(), score);
    }
}

// Writes the 24 golden vectors as per-order manifests for the GPU runner plus the reference answers (found, digest, frozen nodes).
static void write_goldens() {
    std::ofstream ex("../cover/golden_expect.txt");
    std::map<int, std::ofstream*> files;
    auto emit = [&](const auto& arr) {
        for (const auto& t : arr) {
            int n = t.marks;
            if (!files.count(n)) files[n] = new std::ofstream("../cover/golden_o" + std::to_string(n) + ".txt");
            *files[n] << t.id << " " << n;
            for (int i = 0; i < t.length; ++i) *files[n] << " " << t.diffs[i];
            *files[n] << "\n";
            auto ref = solve_cpu_leafbatch(engine.spec(), n, {t.diffs, t.diffs + t.length}, false, n < 20);
            check(ref.valid() && ref.found == t.expected_found, "golden reference");
            ex << t.id << " " << n << " " << ref.found << " " << ref.solution_digest << " " << ref.nodes << "\n";
        }
    };
    emit(GOLDEN_VECTORS_20);
    emit(GOLDEN_VECTORS_OGR30);
    for (auto& f : files) { f.second->close(); delete f.second; }
    printf("wrote golden manifests and golden_expect.txt\n");
}
