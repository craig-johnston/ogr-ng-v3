// ogr_bench: constants and helpers of the ESTIMATE sections (FLEGE-equivalent rate, project-size projection). Host-only.
// Every number in SURVEY_TABLE and CONTEXT_RATIOS is an input from the tree-size survey / earlier measurements, not something this tool measures:
// update them here (and in README.md, section "Constants of the estimates") and nowhere else.
#pragma once
#include <cstdint>

namespace obench {

struct Span { double mid, lo, hi; };   // point value and survey bracket (lo/hi)

// Source of the node totals: survey, fixed-size complete-design, 1 Exa = 1e18 nodes, single pass.
static const char* const SURVEY_SOURCE = "survey, fixed-size complete-design, 1 Exa = 1e18 nodes, single pass";

struct SurveyRow {
    int order;
    Span flege_exa;                   // previous FLEGE cores (FLEGE pruning), Exa nodes, single pass
    Span v31_exa;                     // new core, new pruning (v3.1 profile), Exa nodes, single pass
    double v31_work_lo, v31_work_hi;  // working range of the v3.1 total in Exa (0 = none given)
    double ratio;                     // FLEGE nodes / v3.1 nodes over the full tree (survey)
    double ratio_lo, ratio_hi;        // survey bracket of the ratio (0 = none given)
    double ratio_work_lo, ratio_work_hi;   // working range of the ratio (0 = none given)
};

static const SurveyRow SURVEY_TABLE[] = {
    // order  FLEGE: mid, lo, hi          v3.1: mid, lo, hi        v3.1 working   ratio   bracket       working
    {28,     {58.82, 46.8, 71.5},         {7.154, 5.78, 8.54},     0, 0,          8.22,   0, 0,         0, 0},
    {29,     {84.20, 75.5, 93.7},         {11.90, 11.0, 12.9},     10, 15,        7.08,   6.64, 7.54,   6, 8},
    {30,     {2275.8, 1965, 2660},        {193.29, 169, 220},      160, 220,      11.77,  0, 0,         0, 0},
};
static const int SURVEY_ROWS = (int)(sizeof SURVEY_TABLE / sizeof SURVEY_TABLE[0]);

inline const SurveyRow* survey_row(int order) {
    for (const SurveyRow& r : SURVEY_TABLE) if (r.order == order) return &r;
    return nullptr;
}

// Other FLEGE/v3.1 node ratios, printed as context only (never used for a number).
struct ContextRatio { const char* name; double ratio; const char* note; };
static const ContextRatio CONTEXT_RATIOS[] = {
    {"golden-20 hand-picked fixtures", 11.60, "includes root-killed compact fixtures, overstates the full-tree ratio"},
    {"order-21 heavy-stub sample", 1.36, "measured by this tool: the timed region, where the new pruning helps least"},
    {"complete order 17", 1.34, "exact"},
    {"complete order 18", 1.39, "exact"},
    {"complete order 19", 1.49, "exact"},
    {"complete order 20", 1.705, "exact"},
};
static const int CONTEXT_ROWS = (int)(sizeof CONTEXT_RATIOS / sizeof CONTEXT_RATIOS[0]);

static const int DEFAULT_RATIO_ORDER = 29, DEFAULT_PASSES = 2;
static const double OGR30_384_SLOWDOWN = 0.07;   // assumption, not measured: OGR-30 on the 384-bit profile may be about 7% slower

static const double SEC_PER_DAY = 86400.0, SEC_PER_YEAR = 365.25 * 86400.0;

// Time in seconds to process `exa` x 1e18 nodes `passes` times at `rate` nodes/s.
inline double project_seconds(double exa, int passes, double rate) { return rate > 0 ? exa * 1e18 * (double)passes / rate : 0.0; }

}  // namespace obench
