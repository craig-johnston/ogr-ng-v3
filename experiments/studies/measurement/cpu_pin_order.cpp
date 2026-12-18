// Gap: ogr_search starts N worker threads with no affinity; on the hybrid i5-13500 Windows fills SMT siblings before E cores (D64).
// cpu_pin_order [N]  prints the logical CPUs in fill order (P-core primaries, E cores, then SMT siblings) and, for N threads, the affinity mask (hex).
// Usage from PowerShell:  $m = (& cpu_pin_order.exe 18 | Select-String '^mask=').Line.Substring(5)
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>

int main(int argc, char** argv) {
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    std::vector<char> buf(len);
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len)) { fprintf(stderr, "GetLogicalProcessorInformationEx failed\n"); return 1; }
    struct Core { int eff; std::vector<int> cpus; };
    std::vector<Core> cores;
    int max_eff = 0;
    for (DWORD off = 0; off < len;) {
        auto* p = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + off);
        if (p->Relationship == RelationProcessorCore) {
            Core c; c.eff = p->Processor.EfficiencyClass;
            for (WORD g = 0; g < p->Processor.GroupCount; ++g) {
                const GROUP_AFFINITY& ga = p->Processor.GroupMask[g];
                for (int b = 0; b < 64; ++b) if (ga.Mask & (1ULL << b)) c.cpus.push_back(g * 64 + b);
            }
            max_eff = std::max(max_eff, c.eff);
            cores.push_back(c);
        }
        off += p->Size;
    }
    std::vector<int> order;
    std::vector<int> smt;
    for (int pass = 0; pass < 2; ++pass) {
        const bool want_perf = pass == 0;
        for (auto& c : cores) if ((c.eff == max_eff) == want_perf) { order.push_back(c.cpus[0]); for (size_t i = 1; i < c.cpus.size(); ++i) smt.push_back(c.cpus[i]); }
    }
    order.insert(order.end(), smt.begin(), smt.end());
    printf("order=");
    for (size_t i = 0; i < order.size(); ++i) printf("%s%d", i ? "," : "", order[i]);
    printf("\ncores=%zu logical=%zu performance_class=%d\n", cores.size(), order.size(), max_eff);
    if (argc > 1) {
        const size_t n = std::min<size_t>(std::max(1, atoi(argv[1])), order.size());
        unsigned long long mask = 0;
        for (size_t i = 0; i < n; ++i) if (order[i] < 64) mask |= 1ULL << order[i];
        printf("mask=%llX\n", mask);
    }
    return 0;
}
