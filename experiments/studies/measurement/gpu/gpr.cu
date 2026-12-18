#define OGR_DEV_DEFAULT 1
// GPU panel runner: feeds a manifest of stubs (one order) to the production stub queue + persistent kernel
// (ogr_gpu_search_v32::run from v31_gpu_search.cu, engine selected at compile time) and reports nodes and search time.
//   gpu_panel.exe MANIFEST [--quota Q] [--pool P] [--reps R] [--label L] [--csv FILE] [--cache DIR]
// Manifest lines: <id> <nMarks> <d1> <d2> ... (gaps of the stub prefix). Blank lines and '#' are ignored.
#include "../../../../../src/gpu/v32d_gpu_search.cu"
#include <fstream>
#include <sstream>

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: gpu_panel MANIFEST [--quota Q] [--pool P] [--reps R] [--label L] [--csv FILE] [--cache DIR]\n"); return 1; }
    ogr_gpu_search_v32::Params P;
    int reps = 1;
    std::string label = "run", csv;
    P.quota = 8192; P.pool = 32; P.quiet = true;
    P.cache_dir = "<repo>/build/cache_i";
    for (int i = 2; i + 1 < argc + 0; i += 2) {
        std::string a = argv[i];
        if (a == "--quota") P.quota = atoi(argv[i + 1]);
        else if (a == "--pool") P.pool = atoi(argv[i + 1]);
        else if (a == "--reps") reps = atoi(argv[i + 1]);
        else if (a == "--label") label = argv[i + 1];
        else if (a == "--csv") csv = argv[i + 1];
        else if (a == "--cache") P.cache_dir = argv[i + 1];
        else if (a == "--ckpt") P.ckpt = argv[i + 1];
        else if (a == "--ckpt-sec") P.ckpt_sec = atoi(argv[i + 1]);
        else if (a == "--stop-file") P.stop_file = argv[i + 1];
        else { fprintf(stderr, "bad option %s\n", a.c_str()); return 1; }
    }
    std::ifstream in(argv[1]);
    if (!in) { fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line);
        ogr_gpu_search_v32::Stub s;
        is >> s.id >> s.nMarks;
        for (int d; is >> d;) s.diffs.push_back(d);
        P.stubs.push_back(s);
    }
    printf("manifest %s: %zu stubs, order %d, quota %d pool %d\n", argv[1], P.stubs.size(), P.stubs[0].nMarks, P.quota, P.pool);
    for (int r = 0; r < reps; ++r) {
        ogr_gpu_search_v32::Result R;
        int rc = ogr_gpu_search_v32::run(P, R);
        if (rc) { fprintf(stderr, "run failed rc=%d: %s\n", rc, R.err.c_str()); return rc; }
        unsigned long long nodes = 0, found = 0;
        int done = 0;
        for (auto& x : R.recs) { nodes += x.nodes; found += x.found; done += x.done; }
        printf("INTERRUPTED=%d ", (int)R.interrupted);
        printf("RESULT label=%s rep=%d stubs_done=%d/%zu nodes=%llu found=%llu search_sec=%.4f nodes_per_sec=%.4g upload_sec=%.3f dev=%s\n",
               label.c_str(), r, done, R.recs.size(), nodes, found, R.search_sec, nodes / R.search_sec, R.upload_sec, R.device_name.c_str());
        fflush(stdout);
        if (!csv.empty() && r == 0) {
            FILE* f = fopen(csv.c_str(), "w");
            for (auto& x : R.recs) fprintf(f, "%llu %llu %llu %llu\n", (unsigned long long)x.id, (unsigned long long)x.nodes, (unsigned long long)x.found, (unsigned long long)x.digest);
            fclose(f);
        }
    }
    return 0;
}
