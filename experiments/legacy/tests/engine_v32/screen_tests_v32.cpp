// Tests of the host-side screens (tools/common/screen_keys.h): the scalar port reproduces the research (AVX2) keys on frozen samples, never exceeds the
// length of the known 29- and 30-mark rulers at any supported split, and refuses a tampered certificate.
//   screen_tests_v32 [data_dir=data/v32] [cases_dir=tests/engine_v32/cases]
#include "../../tools/common/screen_keys.h"
#include <cstdlib>

static int g_fail = 0;
static void check(bool ok, const std::string& what) { if (!ok) { ++g_fail; std::printf("  FAIL: %s\n", what.c_str()); } }

static std::vector<std::vector<int>> read_rows(const std::string& path) {
    std::vector<std::vector<int>> rows; std::ifstream in(path); std::string line;
    while (std::getline(in, line)) { if (line.empty() || line[0] == '#') continue; std::istringstream is(line); std::vector<int> r; for (int v; is >> v;) r.push_back(v); rows.push_back(r); }
    return rows;
}

int main(int argc, char** argv) {
    const std::string data = argc > 1 ? argv[1] : "data/v32", cases = argc > 2 ? argv[2] : "tests/engine_v32/cases";
    ogr_screen::RankScreen rs; std::string err;
    check(rs.load(data + "/rank_screen.cert", err), "rank screen certificate loads: " + err);

    // 1. the scalar keys equal the research keys on the frozen samples
    for (int n : {29, 30}) {
        auto stubs = read_rows(cases + "/strict_stubs_n" + std::to_string(n) + ".txt");
        auto keys = read_rows(cases + "/screen_keys_n" + std::to_string(n) + ".txt");
        check(!stubs.empty() && stubs.size() == keys.size(), "sample files agree");
        ogr_screen::PrefixKey pk;
        int bad = 0, differ_between_keys = 0;
        for (size_t i = 0; i < stubs.size() && i < keys.size(); ++i) {
            std::vector<int> g(stubs[i].begin() + 2, stubs[i].end());
            if (i == 0) check(pk.load(data + "/prefix_key.cert", n, (int)g.size(), err), "prefix key certificate loads: " + err);
            check(rs.supports(n, (int)g.size()), "split supported by the rank screen");
            const int k1 = pk.key(g), k2 = rs.key(n, g);
            if (k1 != keys[i][1] || k2 != keys[i][2]) { if (bad++ < 5) std::printf("  stub %d: scalar %d/%d, research %d/%d\n", keys[i][0], k1, k2, keys[i][1], keys[i][2]); }
            differ_between_keys += k1 != k2;
        }
        std::printf("  order %d: %zu stubs, scalar keys differ from the research keys on %d (the two keys differ on %d stubs)\n", n, stubs.size(), bad, differ_between_keys);
        check(bad == 0, "scalar keys == research keys, order " + std::to_string(n));
    }

    // 2. the known rulers (canonical orientation) at every supported split: key <= length
    {
        auto rulers = read_rows(data + "/optimal_rulers.txt");
        int tested = 0;
        for (auto r : rulers) {
            const int n = (int)r.size();
            if (n != 29 && n != 30) continue;
            const int M = n - 1, mid = 2 - (M & 1), p = (M - mid) / 2, q = p + mid;
            if (r[p] + r[q] > r[M] - 1) { const int L = r[M]; std::reverse(r.begin(), r.end()); for (int& v : r) v = L - v; }
            for (int d = n - 19; d <= n - 12; ++d) {
                std::vector<int> g; for (int i = 1; i <= d; ++i) g.push_back(r[i] - r[i - 1]);
                ogr_screen::PrefixKey pk; check(pk.load(data + "/prefix_key.cert", n, d, err), err);
                const int k1 = pk.key(g), k2 = rs.key(n, g);
                check(rs.supports(n, d), "witness split supported");
                check(k1 <= r[M] && k2 <= r[M], "witness prefix key within its length: n=" + std::to_string(n) + " d=" + std::to_string(d) + " keys " + std::to_string(k1) + "/" + std::to_string(k2));
                ++tested;
            }
        }
        std::printf("  witnesses: %d (order, split) states, keys never above the ruler length\n", tested);
        check(tested == 16, "witness states");
    }
    check(!rs.supports(29, 9) && !rs.supports(29, 18) && !rs.supports(28, 10), "unsupported splits are refused");

    // 3. a tampered certificate is refused
    {
        std::ifstream in(data + "/prefix_key.cert", std::ios::binary); std::stringstream ss; ss << in.rdbuf(); std::string t = ss.str();
        t[t.find('8')] = '9';
        const std::string tmp = data + "/_tampered.cert";
        { std::ofstream o(tmp, std::ios::binary); o << t; }
        ogr_screen::PrefixKey pk; std::string e2;
        check(!pk.load(tmp, 29, 10, e2) && e2.find("CRC") != std::string::npos, "tampered prefix key certificate rejected");
        std::remove(tmp.c_str());
    }
    std::printf("%s\n", g_fail ? "FAILED" : "PASS");
    return g_fail ? 1 : 0;
}
