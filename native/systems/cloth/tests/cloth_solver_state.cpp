// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh context and save again gives the same bytes; the loaded
// instances continue bit for bit; a different asset under the same id is refused
// (A-solver.md line 7).
#include "tests/cloth_abi.hpp"

using namespace clt;

namespace {

void run(AbiCloth& world, int from, int to)
{
    for (int s = from; s < to; ++s) {
        for (size_t i = 0; i < world.items.size(); ++i) {
            world.items[i].component_to_world.pos.x = float(s % 100) * 0.5f;
            world.items[i].wind_velocity = ages_vec3{100, 50, 0};
        }
        world.step();
    }
}

}  // namespace

int main()
{
    AbiCloth original(8, 5);
    original.spawn(3);
    run(original, 0, 300);
    const std::vector<uint8_t> blob = original.save();

    AbiCloth loaded(8, 5);
    CHECK(loaded.desc->state_load(loaded.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(loaded.save() == blob);
    // The host keeps its handles across a swap.
    loaded.instances = original.instances;
    loaded.items = original.items;
    loaded.bones = original.bones;
    loaded.results = original.results;
    run(original, 300, 600);
    run(loaded, 300, 600);
    CHECK(loaded.save() == original.save());

    AbiCloth other(8, 5, true, 2);
    CHECK(other.desc->state_load(other.ctx, blob.data(), blob.size()) == AGES_CLOTH_ERR_ASSET_MISMATCH);
    AbiCloth empty(8, 5, true, 1, false);
    CHECK(empty.desc->state_load(empty.ctx, blob.data(), blob.size()) == AGES_ERR_NOT_FOUND);
    printf("AGES-PASS ages_cloth_solver_state\n");
    return 0;
}
