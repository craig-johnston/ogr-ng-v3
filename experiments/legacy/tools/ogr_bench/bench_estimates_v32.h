// Derived from tools/ogr_bench/bench_estimates.h (v3.1) by _internal/work/v32/tools/derive_bench.js. The v3.2 survey columns are estimates, not measurements.
// ogr_bench: constants and helpers of the ESTIMATE sections (FLEGE-equivalent rate, project-size projection). Host-only.
// Every number in SURVEY_TABLE and CONTEXT_RATIOS is an input from the tree-size survey / earlier measurements, not something this tool measures:
// update them here (and in README.md, section "Constants of the estimates") and nowhere else.
#pragma once
#include <cstdint>

namespace obench {

struct Span { double mid, lo, hi; };   // point value and survey bracket (lo/hi)

// Source of the node totals: survey, fixed-size complete-design, 1 Exa = 1e18 nodes, single pass.
// v3.2: the v3.2 columns are ESTIMATES = v3.2 survey totals x the measured placement fraction of the v3.2 profile (WT-free), see DECISIONS.md D04b.
static const char* const SURVEY_SOURCE = "survey, fixed-size complete-design, 1 Exa = 1e18 nodes, single pass";

struct SurveyRow {
    int order;
    Span flege_exa;                   // previous FLEGE cores (FLEGE pruning), Exa nodes, single pass
    Span v32_exa;                     // new core, new pruning (v3.2 profile), Exa nodes, single pass
    double v32_work_lo, v32_work_hi;  // working range of the v3.2 total in Exa (0 = none given)
    double ratio;                     // FLEGE nodes / v3.2 nodes over the full tree (survey)
    double ratio_lo, ratio_hi;        // survey bracket of the ratio (0 = none given)
    double ratio_work_lo, ratio_work_hi;   // working range of the ratio (0 = none given)
};

static const SurveyRow SURVEY_TABLE[] = {
    // order  FLEGE: mid, lo, hi          v3.2: mid, lo, hi        v3.2 working   ratio   bracket       working
    {28, {58.82, 46.8, 71.5}, {4.872, 3.936, 5.816}, 0, 0, 12.07, 0, 0, 0, 0},
    {29, {84.20, 75.5, 93.7}, {9.591, 8.866, 10.40}, 8.060, 12.09, 8.779, 8.238, 9.355, 7.444, 9.926},
    {30, {2275.8, 1965, 2660}, {134.9, 118.0, 153.6}, 111.7, 153.6, 16.87, 0, 0, 0, 0},
};
static const int SURVEY_ROWS = (int)(sizeof SURVEY_TABLE / sizeof SURVEY_TABLE[0]);

inline const SurveyRow* survey_row32(int order) {
    for (const SurveyRow& r : SURVEY_TABLE) if (r.order == order) return &r;
    return nullptr;
}

// Other FLEGE/v3.2 node ratios, printed as context only (never used for a number).
struct ContextRatio { const char* name; double ratio; const char* note; };
static const ContextRatio CONTEXT_RATIOS[] = {
    {"golden-20 hand-picked fixtures", 8.39, "FLEGE / v3.2 on the golden fixtures (11.60 x 43,038,540 / 59,488,137); the fixtures depend on the dropped WT rule more than the full tree does"},
    {"complete order 17", 1.59, "exact: FLEGE 69,285,578,418 / v3.2 43,673,870,311 (v3.2 measured on CPU and GPU)"},
    {"complete order 18", 2.22, "exact: FLEGE 94,880,366,200 / v3.2 42,707,130,693 (v3.2 measured on CPU and GPU)"},
};
static const int CONTEXT_ROWS = (int)(sizeof CONTEXT_RATIOS / sizeof CONTEXT_RATIOS[0]);

static const int DEFAULT_RATIO_ORDER = 29, DEFAULT_PASSES = 2;
static const double OGR30_384_SLOWDOWN = 0.07;   // assumption, not measured: OGR-30 on the 384-bit profile may be about 7% slower

static const double SEC_PER_DAY = 86400.0, SEC_PER_YEAR = 365.25 * 86400.0;

// Time in seconds to process `exa` x 1e18 nodes `passes` times at `rate` nodes/s.
inline double project_seconds(double exa, int passes, double rate) { return rate > 0 ? exa * 1e18 * (double)passes / rate : 0.0; }

}  // namespace obench
