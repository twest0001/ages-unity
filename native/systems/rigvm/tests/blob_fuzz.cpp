// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Corrupt programs must be refused or run without a memory fault. Meant to run
// under the sanitizers.
#include <stddef.h>

#include "ages/animcore/asset_blob.hpp"
#include "rigvm_test.hpp"

using namespace rv_test;

int main()
{
    Lib lib;
    Blob h, program;
    lib.chain(3, h);
    lib.add(kHierarchy, h);
    CHECK(loop_graph().compile(lib, program) == AGES_OK);
    const std::vector<ages_transform> in = rest_pose(3);
    std::vector<ages_transform> out;
    std::vector<uint8_t> copy(program.size + 16);
    uint8_t* aligned = copy.data() + (16 - reinterpret_cast<uintptr_t>(copy.data()) % 16) % 16;

    uint32_t seed = 1;
    for (uint32_t round = 0; round < 4000; ++round) {
        memcpy(aligned, program.data, program.size);
        for (uint32_t k = 0; k < 1 + round % 3; ++k) {
            seed = seed * 1664525u + 1013904223u;
            const uint64_t at = sizeof(ages_asset_header) + (seed >> 8) % (program.size - sizeof(ages_asset_header));
            aligned[at] = static_cast<uint8_t>(aligned[at] ^ (1u << (seed % 8)));
        }
        // Re-seal the blob, so the program validator sees the damage and not
        // just the hash check.
        const uint64_t hash = ages::anim::fnv1a64(aligned + sizeof(ages_asset_header),
                                                  program.size - sizeof(ages_asset_header));
        memcpy(aligned + offsetof(ages_asset_header, content_hash), &hash, sizeof hash);
        if (lib.api->asset_register(lib.ctx, kProgram, aligned, program.size, AGES_ASSET_REG_COPY) != AGES_OK) {
            continue;
        }
        const ages_rigvm_instance inst = lib.instance(kProgram, 1000);
        lib.run(inst, in, out);
        CHECK(lib.api->instance_destroy(lib.ctx, inst) == AGES_OK);
        CHECK(lib.api->asset_unregister(lib.ctx, kProgram) == AGES_OK);
    }
    return 0;
}
