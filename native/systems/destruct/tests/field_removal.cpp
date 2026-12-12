// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Field sampling, strain, kill and anchor fields, and removal after breaking.
#include <math.h>

#include "destruct_test.hpp"

using namespace test;

static ages_destruct_field_node node(int32_t type, float magnitude)
{
    ages_destruct_field_node n = {};
    n.type = type;
    n.child_a = n.child_b = -1;
    n.magnitude = magnitude;
    n.max_range = 1.0f;
    n.falloff = AGES_DESTRUCT_FALLOFF_LINEAR;
    n.rotation.w = 1.0f;
    return n;
}

static ages_destruct_field_cmd command(int32_t target, const ages_destruct_field_node* n)
{
    ages_destruct_field_cmd c = {};
    c.size = sizeof(c);
    c.version = AGES_DESTRUCT_FIELD_CMD_VERSION;
    c.target = target;
    c.nodes = {n, 1, sizeof(*n), 0};
    return c;
}

static void samples_radial_falloff()
{
    Fixture f;
    ages_destruct_field_node n = node(AGES_DESTRUCT_FIELD_RADIAL_FALLOFF, 10.0f);
    n.radius = 2.0f;
    const ages_destruct_field_cmd cmd = command(AGES_DESTRUCT_TARGET_STRAIN, &n);
    const ages_vec3 at[3] = {{0, 0, 0}, {1, 0, 0}, {3, 0, 0}};
    float out[3] = {-1, -1, -1};
    ages_destruct_field_batch batch = {};
    batch.cmd = &cmd;
    batch.positions = {at, 3, sizeof(ages_vec3), 0};
    batch.out = {out, 3, sizeof(float), 0};
    CHECK(f.api->field_sample_range(f.ctx, &batch, 0, 3) == AGES_OK);
    CHECK(fabsf(out[0] - 10.0f) < 1e-5f && fabsf(out[1] - 5.0f) < 1e-5f && out[2] == 0.0f);
}

static void strain_field_breaks_all()
{
    Fixture f;
    const std::vector<uint8_t> blob = bar_asset(10);
    CHECK(f.api->asset_register(f.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    const ages_destruct_object object = f.spawn(1);
    f.ops();
    const ages_destruct_field_node n = node(AGES_DESTRUCT_FIELD_UNIFORM_SCALAR, 200.0f);
    const ages_destruct_field_cmd cmd = command(AGES_DESTRUCT_TARGET_STRAIN, &n);
    CHECK(f.api->fields_apply(f.ctx, f.world, &cmd, 1) == AGES_OK);
    f.step();
    f.ops();
    ages_destruct_object_info info = {};
    CHECK(f.api->object_info(f.ctx, f.world, object, &info) == AGES_OK);
    CHECK(info.released_count == 10 && info.body_count == 10);
}

static void kill_field_removes_a_piece()
{
    Fixture f;
    const std::vector<uint8_t> blob = bar_asset(10);
    CHECK(f.api->asset_register(f.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    f.spawn(1);
    f.ops();
    ages_destruct_field_node n = node(AGES_DESTRUCT_FIELD_RADIAL_FALLOFF, 1.0f);
    n.position = {0.5f, 0, 0}; // the first piece's centre; the next is 1 away
    n.radius = 0.9f;
    const ages_destruct_field_cmd cmd = command(AGES_DESTRUCT_TARGET_KILL, &n);
    CHECK(f.api->fields_apply(f.ctx, f.world, &cmd, 1) == AGES_OK);
    const auto ops = f.ops();
    CHECK(ops.size() == 1 && ops[0].kind == AGES_DESTRUCT_OP_BODY_SET_SHAPES && ops[0].shape_count == 9);
    f.step(); // an end piece: the rest still holds together
    CHECK(f.ops().empty());
}

static void killing_the_middle_splits_the_body()
{
    Fixture f;
    const std::vector<uint8_t> blob = bar_asset(10);
    CHECK(f.api->asset_register(f.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    const ages_destruct_object object = f.spawn(1);
    f.ops();
    ages_destruct_field_node n = node(AGES_DESTRUCT_FIELD_RADIAL_FALLOFF, 1.0f);
    n.position = {4.5f, 0, 0};
    n.radius = 0.9f;
    const ages_destruct_field_cmd cmd = command(AGES_DESTRUCT_TARGET_KILL, &n);
    CHECK(f.api->fields_apply(f.ctx, f.world, &cmd, 1) == AGES_OK);
    f.ops();
    f.step();
    uint32_t created = 0;
    for (const auto& op : f.ops()) created += op.kind == AGES_DESTRUCT_OP_BODY_CREATE;
    ages_destruct_object_info info = {};
    CHECK(f.api->object_info(f.ctx, f.world, object, &info) == AGES_OK);
    CHECK(created == 1 && info.body_count == 2 && info.released_count == 0);
}

static void anchor_fields_change_the_body_type()
{
    Fixture f;
    const std::vector<uint8_t> blob = bar_asset(10, 0);
    CHECK(f.api->asset_register(f.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    f.spawn(1);
    f.ops();
    const ages_destruct_field_node n = node(AGES_DESTRUCT_FIELD_UNIFORM_SCALAR, 1.0f);
    ages_destruct_field_cmd cmd = command(AGES_DESTRUCT_TARGET_RELEASE_ANCHOR, &n);
    CHECK(f.api->fields_apply(f.ctx, f.world, &cmd, 1) == AGES_OK);
    auto ops = f.ops();
    CHECK(ops.size() == 1 && ops[0].kind == AGES_DESTRUCT_OP_BODY_SET_TYPE && ops[0].type == AGES_DESTRUCT_BODY_DYNAMIC);
    cmd.target = AGES_DESTRUCT_TARGET_ANCHOR;
    CHECK(f.api->fields_apply(f.ctx, f.world, &cmd, 1) == AGES_OK);
    ops = f.ops();
    CHECK(ops.size() == 1 && ops[0].type == AGES_DESTRUCT_BODY_KINEMATIC);
}

static void broken_pieces_are_removed()
{
    Fixture f;
    const std::vector<uint8_t> blob = bar_asset(3, AGES_DESTRUCT_INDEX_NONE, AGES_DESTRUCT_REMOVE_ON_BREAK);
    CHECK(f.api->asset_register(f.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    const ages_destruct_object object = f.spawn(1);
    const ages_destruct_body body = f.ops()[0].body;
    f.hit(body, 2, 150.0f); // the end piece: one released body, one remainder
    uint32_t destroyed = 0;
    for (int i = 0; i < 12; ++i) {
        f.step();
        for (const auto& op : f.ops()) destroyed += op.kind == AGES_DESTRUCT_OP_BODY_DESTROY;
    }
    ages_destruct_object_info info = {};
    CHECK(f.api->object_info(f.ctx, f.world, object, &info) == AGES_OK);
    CHECK(destroyed == 1 && info.body_count == 1);
}

int main()
{
    samples_radial_falloff();
    strain_field_breaks_all();
    kill_field_removes_a_piece();
    killing_the_middle_splits_the_body();
    broken_pieces_are_removed();
    anchor_fields_change_the_body_type();
    return finish("field_removal");
}
