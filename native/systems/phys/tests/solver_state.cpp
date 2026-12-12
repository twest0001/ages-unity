// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh context, save again: identical bytes. Continuing after
// the load matches the run that never swapped, bit for bit.
#include "solver_scene.hpp"

using namespace test;

static void swap_at(const ages_space& space, int frames)
{
    Phys a(space);
    Scene scene_a = mixed_scene(a);
    advance(a, scene_a, frames);
    Blob first;
    save(a, first);

    Phys b(space);
    register_geometry(b);
    CHECK_OK(b.desc->state_load(b.ctx, first.data, first.size));
    Blob again;
    save(b, again);
    CHECK(same_bytes(first, again));

    Scene scene_b = scene_a;
    for (int step = 0; step < 600; ++step) {
        advance(a, scene_a);
        advance(b, scene_b);
        if (step % 50 == 49 || step < 5) {
            Blob x, y;
            save(a, x);
            save(b, y);
            if (!same_bytes(x, y)) {
                fprintf(stderr, "diverged %d frames after the swap at %d\n", step + 1, frames);
                exit(1);
            }
        }
    }
}

static void rejects(const ages_space& space)
{
    Phys a(space);
    Scene scene = mixed_scene(a, 8);
    advance(a, scene, 30);
    Blob blob;
    save(a, blob);

    Phys b(space);
    // Without the geometry the load fails and leaves no world.
    CHECK(b.desc->state_load(b.ctx, blob.data, blob.size) == AGES_ERR_NOT_FOUND);
    register_geometry(b);
    CHECK_OK(b.desc->state_load(b.ctx, blob.data, blob.size));
    // A damaged blob is refused and the loaded worlds stay.
    blob.data[blob.size / 2] ^= 1;
    CHECK(b.desc->state_load(b.ctx, blob.data, blob.size) == AGES_ERR_CORRUPT_DATA);
    ages_phys_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_PHYS_STATS_VERSION;
    CHECK_OK(b.api->world_stats(b.ctx, scene.world, &stats));
    CHECK(stats.bodies_dynamic > 8);
}

int main()
{
    swap_at(space_ue(), 1);
    swap_at(space_unity(), 45);
    swap_at(space_godot(), 400);
    rejects(space_cli());
    printf("AGES-PASS ages_phys_solver_state\n");
    return 0;
}
