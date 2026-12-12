// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: none; exercises code derived from Engine/Plugins/Mutable (it includes derived headers).
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Kernels on tiny inputs with answers worked out by hand. */
#include <string.h>

#include "../../geom/tests/test_host.hpp"
#include "ages/ages_customc.h"
#include "ages/epic/custom_data.hpp"

using namespace ages::custom;

namespace {

Image plain(const Context& c, uint16_t w, uint16_t h, float r, float g, float b, float a)
{
    Image out;
    CHECK(op_image_plain_color(c, out, FVector4f(r, g, b, a), w, h, AGES_CUSTOM_FORMAT_RGBA8, 1));
    return out;
}

Mesh triangle(float size, uint32_t first_id)
{
    Mesh m;
    m.positions.Add(FVector3f(0, 0, 0));
    m.positions.Add(FVector3f(size, 0, 0));
    m.positions.Add(FVector3f(0, size, 0));
    for (uint32_t i = 0; i < 3; ++i) {
        m.vertex_ids.Add(first_id + i);
        m.indices.Add(i);
    }
    return m;
}

void images(const Context& c)
{
    /* Mip sizes round up: 5x3 has 5x3, 3x2, 2x1, 1x1. */
    CHECK(image_mip_bytes(5, 3, AGES_CUSTOM_FORMAT_L8, 1) == 6);
    CHECK(image_mip_bytes(5, 3, AGES_CUSTOM_FORMAT_L8, 3) == 1);

    const Image red = plain(c, 2, 2, 1, 0, 0, 1);
    CHECK(red.data.Num() == 16 && red.data[0] == 255 && red.data[1] == 0 && red.data[3] == 255);

    Image grey;
    CHECK(op_image_pixel_format(c, grey, red, AGES_CUSTOM_FORMAT_L8));
    CHECK(grey.data.Num() == 4 && grey.data[0] == 76); /* (77 * 255) >> 8 */

    Image mips;
    CHECK(op_image_mipmap(c, mips, red, 0, 0, 0));
    CHECK(mips.mips == 2 && mips.data.Num() == 20 && mips.data[16] == 255);

    Image inverted;
    CHECK(op_image_invert(c, inverted, red));
    CHECK(inverted.data[0] == 0 && inverted.data[1] == 255 && inverted.data[3] == 255);

    const Image half = plain(c, 2, 2, 0.5f, 0.5f, 0.5f, 1);
    Image product;
    CHECK(op_image_layer(c, product, red, half, nullptr, AGES_CUSTOMC_BLEND_MULTIPLY, 255, 3, 0));
    CHECK(product.data[0] == 127 && product.data[1] == 0 && product.data[3] == 255);

    Image wide;
    CHECK(op_image_resize(c, wide, red, 4, 3));
    CHECK(wide.width == 4 && wide.height == 3 && wide.data[0] == 255 && wide.data[1] == 0);

    Image out;
    CHECK(!op_image_patch(c, out, red, red, 1, 0)); /* does not fit */
}

void meshes(const Context& c)
{
    const Mesh a = triangle(1, 0), b = triangle(2, 10);
    Mesh merged;
    CHECK(op_mesh_merge(c, merged, a, b));
    CHECK(merged.vertex_count() == 6 && merged.indices.Num() == 6 && merged.indices[3] == 3);

    Mesh mask;
    mask.positions.Add(FVector3f(0, 0, 0));
    mask.vertex_ids.Add(10);
    Mesh any, all;
    CHECK(op_mesh_remove_mask(c, any, merged, mask, 1));
    CHECK(any.vertex_count() == 3 && any.indices.Num() == 3);
    CHECK(op_mesh_remove_mask(c, all, merged, mask, 0));
    CHECK(all.vertex_count() == 6 && all.indices.Num() == 6);

    Mesh base = triangle(1, 0);
    Morph morph;
    morph.name_id = 7;
    MorphDelta delta = {};
    delta.vertex_id = 1;
    delta.position[2] = 2.0f;
    morph.deltas.Add(delta);
    base.morphs.Add(morph);
    Mesh moved;
    CHECK(op_mesh_morph(c, moved, base, 7, 0.5f));
    CHECK(moved.positions[1].Z == 1.0f && moved.positions[0].Z == 0.0f);
}

void layouts_and_differences(const Context& c)
{
    /* Two 1x1 blocks: the resizeable grid doubles x first. */
    Layout two, packed;
    two.blocks.Add(Block{1, 0, 0, 1, 1, 0, 0});
    two.blocks.Add(Block{2, 0, 0, 1, 1, 0, 0});
    CHECK(op_layout_pack(c, packed, two));
    CHECK(packed.grid_x == 2 && packed.grid_y == 1);
    CHECK(packed.blocks[0].min_x == 0 && packed.blocks[1].min_x == 1 && packed.blocks[1].min_y == 0);

    /* A fixed 2x2 layout halves a 4x4 block on each axis. */
    Layout big, shrunk;
    big.strategy = 1; /* fixed */
    big.max_x = big.max_y = 2;
    big.blocks.Add(Block{1, 0, 0, 4, 4, 0, 0});
    CHECK(op_layout_pack(c, shrunk, big));
    CHECK(shrunk.grid_x == 2 && shrunk.grid_y == 2);
    CHECK(shrunk.blocks[0].size_x == 2 && shrunk.blocks[0].size_y == 2);

    /* Only the vertex that moved is in the difference. */
    Mesh base = triangle(1, 0), target = triangle(1, 0), diff;
    target.positions[2].Z = 3.0f;
    CHECK(op_mesh_difference(c, diff, base, target));
    CHECK(diff.morphs.Num() == 1 && diff.morphs[0].deltas.Num() == 1);
    CHECK(diff.morphs[0].deltas[0].vertex_id == 2 && diff.morphs[0].deltas[0].position[2] == 3.0f);

    /* 3 -> 2 pixels is under 2x, so bilinear: samples at 0 and 1.5. */
    Image line, narrow;
    CHECK(image_init(line, 3, 1, 1, AGES_CUSTOM_FORMAT_L8));
    line.data[0] = 0;
    line.data[1] = 100;
    line.data[2] = 200;
    CHECK(op_image_resize(c, narrow, line, 2, 1));
    CHECK(narrow.data[0] == 0 && narrow.data[1] == 150);
}

/* Serial and parallel runs give the same bytes. */
void determinism(const Context& serial, const Context& parallel)
{
    const Image source = plain(serial, 64, 64, 0.25f, 0.5f, 0.75f, 1);
    Image a, b;
    CHECK(op_image_resize(serial, a, source, 129, 33));
    CHECK(op_image_resize(parallel, b, source, 129, 33));
    CHECK(a.data.Num() == b.data.Num() && memcmp(a.data.GetData(), b.data.GetData(), size_t(a.data.Num())) == 0);
}

} // namespace

int main()
{
    TestHost host(4);
    ages::portcore::set_host(&host.api);
    {
        const Context serial = {&host.api, false}, parallel = {&host.api, true};
        images(serial);
        meshes(serial);
        layouts_and_differences(serial);
        determinism(serial, parallel);
    }
    ages::portcore::set_host(nullptr);
    CHECK(host.live.load() == 0);
    return 0;
}
