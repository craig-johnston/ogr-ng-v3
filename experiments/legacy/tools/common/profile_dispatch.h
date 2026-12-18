// --profile v3.1|v3.2 for the tools. Every tool is compiled twice (the v3.1 source and a v3.2 copy derived from it by
// _internal/work/v32/tools/derive_tools.js, each with its own namespaces and engines); this header picks one at start-up.
// v3.1 is the default; the option may appear anywhere on the command line and is removed before the tool sees the arguments.
// A v3.1 run takes exactly the code path it always had.
#pragma once
#include <cstdio>
#include <cstring>
#include <vector>

typedef int (*ogr_tool_main_fn)(int, char**);

static inline int ogr_profile_dispatch(int argc, char** argv, ogr_tool_main_fn v31, ogr_tool_main_fn v32) {
    int profile = 31;
    std::vector<char*> args;
    for (int i = 0; i < argc; ++i) {
        const char* a = argv[i];
        const char* val = nullptr;
        if (i > 0 && std::strcmp(a, "--profile") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--profile needs v3.1 or v3.2\n"); return 1; }
            val = argv[++i];
        } else if (i > 0 && std::strncmp(a, "--profile=", 10) == 0) {
            val = a + 10;
        }
        if (val) {
            if (std::strcmp(val, "v3.1") == 0 || std::strcmp(val, "3.1") == 0) profile = 31;
            else if (std::strcmp(val, "v3.2") == 0 || std::strcmp(val, "3.2") == 0) profile = 32;
            else { std::fprintf(stderr, "unknown profile '%s' (use v3.1 or v3.2)\n", val); return 1; }
            continue;
        }
        args.push_back(argv[i]);
    }
    args.push_back(nullptr);
    return (profile == 32 ? v32 : v31)((int)args.size() - 1, args.data());
}
