// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "core_test.hpp"

int main()
{
    Frame f;
    f.run(); // everything off
    CHECK(f.out.passes == 0u);
    CHECK((f.out.dirty & AGES_POST_DIRTY_RESOURCES) == 0u);
    CHECK((f.out.dirty & AGES_POST_DIRTY_HISTORY) != 0u);

    f.settings.features = AGES_POST_FEATURE_DEPTH_OF_FIELD | AGES_POST_FEATURE_CONVOLUTION_BLOOM;
    f.settings.depth_of_field.focal_distance_m = 3.0f;
    f.run();
    CHECK((f.out.dirty & AGES_POST_DIRTY_RESOURCES) != 0u);
    CHECK((f.out.dirty & AGES_POST_DIRTY_BOKEH_LUT) != 0u);
    CHECK((f.out.dirty & AGES_POST_DIRTY_BLOOM_KERNEL) != 0u);
    CHECK(f.out.sizes.dof_gather_width == 960u && f.out.sizes.dof_gather_height == 540u);
    CHECK(f.out.sizes.bloom_fft_width == 2048u && f.out.sizes.bloom_fft_height == 2048u);

    f.run(); // nothing changed
    CHECK(f.out.dirty == 0u);

    f.settings.depth_of_field.blade_count = 8;
    f.run();
    CHECK(f.out.dirty == AGES_POST_DIRTY_BOKEH_LUT);

    f.input.view_width = f.input.buffer_width = 1280u;
    f.input.view_height = f.input.buffer_height = 720u;
    f.run();
    CHECK((f.out.dirty & AGES_POST_DIRTY_RESOURCES) != 0u);
    CHECK((f.out.dirty & AGES_POST_DIRTY_BLOOM_KERNEL) != 0u);
    return 0;
}
