// --profile v3.1|v3.2 dispatcher (default v3.1). See tools/common/profile_dispatch.h.
#include "../common/profile_dispatch.h"
int ogr_search_main_v31(int argc, char** argv);
int ogr_search_main_v32(int argc, char** argv);
int main(int argc, char** argv) { return ogr_profile_dispatch(argc, argv, ogr_search_main_v31, ogr_search_main_v32); }
