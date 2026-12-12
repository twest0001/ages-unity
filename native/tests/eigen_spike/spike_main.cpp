// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Loads the spike library with a counting host allocator and checks residuals.
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

#include "ages/ages_abi.h"

namespace {
int g_allocs = 0, g_frees = 0;
void* AGES_CALL host_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    void* p = nullptr;
    if (posix_memalign(&p, align < sizeof(void*) ? sizeof(void*) : (size_t)align, (size_t)size)) return nullptr;
    ++g_allocs;
    return p;
}
void AGES_CALL host_free(void*, void* p) { ++g_frees; free(p); }
void AGES_CALL host_log(void*, int32_t, const char*, const char* msg) { fprintf(stderr, "%s\n", msg); }
}  // namespace

int main(int argc, char** argv)
{
    void* lib = dlopen(argc > 1 ? argv[1] : "./libeigen_spike.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    typedef int (*Fn)(const ages_host_api*, int, double*);
    Fn fn = (Fn)dlsym(lib, "eigen_spike");
    ages_host_api host = {};
    host.size = sizeof(host);
    host.version = AGES_HOST_API_VERSION;
    host.mem_alloc = host_alloc;
    host.mem_free = host_free;
    host.log = host_log;
    double r[3] = {1, 1, 1};
    fn(&host, 32, r);
    int ok = dlclose(lib) == 0;
    const char* names[3] = {"LDLT 3x3", "SimplicialLDLT 1024", "BiCGSTAB+ILUT 1024"};
    for (int i = 0; i < 3; ++i) {
        printf("%s residual %.3g\n", names[i], r[i]);
        ok = ok && r[i] < 1e-8;
    }
    printf("host allocator: %d allocs, %d frees\n", g_allocs, g_frees);
    ok = ok && g_allocs == g_frees;
    printf("%s eigen spike\n", ok ? "AGES-PASS" : "AGES-FAIL");
    return ok ? 0 : 1;
}
