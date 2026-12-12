// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Thresholds, island split, anchoring, propagation and a state round trip on a bar
// of pieces.
#include "destruct_test.hpp"

using namespace test;

static uint32_t count_kind(const std::vector<ages_destruct_op>& ops, int32_t kind)
{
    uint32_t n = 0;
    for (const auto& op : ops) n += op.kind == kind;
    return n;
}

static void breaks_and_splits()
{
    Fixture f;
    const std::vector<uint8_t> blob = bar_asset(10);
    CHECK(f.api->asset_register(f.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    const ages_destruct_object object = f.spawn(1);
    auto ops = f.ops();
    CHECK(ops.size() == 1 && ops[0].kind == AGES_DESTRUCT_OP_BODY_CREATE);
    CHECK(ops[0].shape_count == 10 && ops[0].type == AGES_DESTRUCT_BODY_DYNAMIC);
    const ages_destruct_body body = ops[0].body;

    f.hit(body, 4, 99.0f); // under the threshold
    f.step();
    CHECK(f.ops().empty());

    f.hit(body, 4, 150.0f);
    f.step();
    ops = f.ops();
    // Piece 4 breaks off: pieces 0-3 stay as the old body, 5-9 become another.
    CHECK(count_kind(ops, AGES_DESTRUCT_OP_BODY_CREATE) == 2);
    CHECK(count_kind(ops, AGES_DESTRUCT_OP_BODY_SET_SHAPES) == 1);
    uint32_t shapes = 0;
    for (const auto& op : ops) shapes += op.shape_count;
    CHECK(shapes == 10);

    ages_destruct_object_info info = {};
    CHECK(f.api->object_info(f.ctx, f.world, object, &info) == AGES_OK);
    CHECK(info.body_count == 3 && info.released_count == 1);
    CHECK(info.flags & AGES_DESTRUCT_OBJECT_STATE_BROKEN);

    // Save, load into a second image, save again: same bytes.
    std::vector<uint8_t> first, second;
    ages_writer w = {&first, write_vector};
    CHECK(f.desc->state_save(f.ctx, &w) == AGES_OK);
    Fixture g;
    CHECK(g.api->asset_register(g.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    CHECK(g.desc->state_load(g.ctx, first.data(), first.size()) == AGES_OK);
    w.user = &second;
    CHECK(g.desc->state_save(g.ctx, &w) == AGES_OK);
    CHECK(first == second);

    CHECK(f.api->object_destroy(f.ctx, f.world, object) == AGES_OK);
    CHECK(count_kind(f.ops(), AGES_DESTRUCT_OP_BODY_DESTROY) == 3);
    CHECK(f.api->object_info(f.ctx, f.world, object, &info) == AGES_ERR_INVALID_HANDLE);
    CHECK(f.api->asset_unregister(f.ctx, 1) == AGES_OK);
}

static void anchored_island_stays()
{
    Fixture f;
    const std::vector<uint8_t> blob = bar_asset(10, 0);
    CHECK(f.api->asset_register(f.ctx, 2, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    f.spawn(2);
    auto ops = f.ops();
    CHECK(ops.size() == 1 && ops[0].type == AGES_DESTRUCT_BODY_KINEMATIC);
    const ages_destruct_body body = ops[0].body;
    f.hit(body, 4, 150.0f);
    f.step();
    uint32_t kinematic = 0, dynamic = 0;
    for (const auto& op : f.ops()) {
        if (op.type == AGES_DESTRUCT_BODY_KINEMATIC) ++kinematic;
        else ++dynamic;
    }
    CHECK(kinematic == 1 && dynamic == 2);
}

// A released piece hands its excess strain to its neighbours, one ring per step.
static void propagates_one_ring_per_step()
{
    Fixture f;
    const std::vector<uint8_t> blob = bar_asset(10, AGES_DESTRUCT_INDEX_NONE, 0, 1.0f);
    CHECK(f.api->asset_register(f.ctx, 3, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    const ages_destruct_object object = f.spawn(3);
    const ages_destruct_body body = f.ops()[0].body;
    ages_destruct_object_info info = {};
    info.size = sizeof(info);
    info.version = AGES_DESTRUCT_OBJECT_INFO_VERSION;

    // 400 against 100, two neighbours: 150 each.
    f.hit(body, 4, 400.0f);
    f.step();
    f.ops();
    CHECK(f.api->object_info(f.ctx, f.world, object, &info) == AGES_OK && info.released_count == 1);
    // The neighbours break; each has one neighbour left and passes on 50.
    f.step();
    f.ops();
    CHECK(f.api->object_info(f.ctx, f.world, object, &info) == AGES_OK && info.released_count == 3);
    f.step();
    CHECK(f.ops().empty());
}

int main()
{
    breaks_and_splits();
    anchored_island_stays();
    propagates_one_ring_per_step();
    return finish("runtime_break");
}
