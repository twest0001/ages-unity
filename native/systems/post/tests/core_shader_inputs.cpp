// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The constant rows the depth of field and convolution bloom shaders read: what
// they are when each effect is on, and that they are zero when it is off.
#include "core_test.hpp"

int main()
{
    Frame f;
    f.run();
    const ages_post_gpu_constants off = f.constants;
    // Nothing on: every depth of field and bloom row is zero.
    CHECK(off.dof.coc.x == 0.0f && off.dof.gather.x == 0u && off.dof.tiles.x == 0u);
    CHECK(off.bloom.setup.x == 0.0f && off.bloom.fft.x == 0u);

    f.settings.features = AGES_POST_FEATURE_DEPTH_OF_FIELD;
    f.settings.depth_of_field.focal_distance_m = 4.0f;
    f.run();
    const ages_post_gpu_dof& d = f.constants.dof;
    // The gather runs at half resolution by default, in 8 pixel coc tiles of the full view.
    CHECK(d.gather.x == 960u && d.gather.y == 540u && d.gather.z == 5u && d.gather.w == 2u);
    CHECK(d.tiles.x == 240u && d.tiles.y == 135u);
    CHECK_NEAR(d.coc.y, 4.0f, 1.0e-5);
    CHECK(d.coc.x > 0.0f);
    // Largest radii: foreground limit is the quality block's share of the width; the background
    // limit is never above it and never above the radius at infinity.
    CHECK_NEAR(d.coc.z, 0.025f * 1920.0f, 1.0e-3);
    CHECK(d.coc.w <= d.coc.z + 1.0e-4f && d.coc.w <= d.coc.x + 1.0e-4f);
    CHECK(f.out.max_foreground_coc_px == d.coc.z);

    // A wider aperture (smaller f-stop) gives a larger radius at infinity.
    const float wide_f = d.coc.x;
    f.settings.depth_of_field.fstop = f.settings.depth_of_field.fstop * 2.0f;
    f.run();
    CHECK(f.constants.dof.coc.x < wide_f);

    // The cinematic preset gathers at full resolution with more rings.
    post_core_quality_preset(AGES_POST_PRESET_CINEMATIC, &f.quality);
    f.run();
    CHECK(f.constants.dof.gather.x == 1920u && f.constants.dof.gather.w == 1u && f.constants.dof.gather.z == 6u);

    // Bloom rows.
    Frame b;
    b.settings.features = AGES_POST_FEATURE_CONVOLUTION_BLOOM;
    b.settings.bloom.intensity = 0.75f;
    b.settings.bloom.scatter_dispersion = 0.5f;
    b.run();
    const ages_post_gpu_bloom& l = b.constants.bloom;
    CHECK_NEAR(l.setup.x, 0.75f, 1.0e-6);
    CHECK_NEAR(l.setup.y, 0.5f, 1.0e-6);
    CHECK(l.fft.x == b.out.sizes.bloom_fft_width && l.fft.y == b.out.sizes.bloom_fft_height);
    CHECK((l.fft.x & (l.fft.x - 1u)) == 0u && (l.fft.y & (l.fft.y - 1u)) == 0u); // powers of two
    CHECK(l.fft.z == 1u);
    CHECK((b.out.passes & AGES_POST_PASS_BLOOM) != 0u && (b.out.passes & AGES_POST_PASS_DIRT_MASK) == 0u);

    // A dirt mask adds its pass.
    b.settings.bloom.dirt_intensity = 1.0f;
    b.run();
    CHECK((b.out.passes & AGES_POST_PASS_DIRT_MASK) != 0u);
    CHECK_NEAR(b.constants.bloom.dirt.w, 1.0f, 1.0e-6);
    return 0;
}
