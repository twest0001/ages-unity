// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared helpers for the rigvm tests: a library instance, a bone chain, a graph
// writer over `compile` and a one-frame runner.
#ifndef AGES_RIGVM_TEST_HPP
#define AGES_RIGVM_TEST_HPP

#include <string.h>

#include <vector>

#include "ages/ages_rigvm.h"
#include "ages/ages_rigvm_blob.h"
#include "systems/anim/tests/anim_test.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace rv_test {

using anim_test::AnimHost;
using anim_test::Blob;

constexpr ages_asset_id kHierarchy = 1;
constexpr ages_asset_id kProgram = 2;

inline ages_transform transform(float x, float y, float z)
{
    ages_transform t = {};
    t.rot.w = 1.0f;
    t.pos = {x, y, z};
    t.scale = {1, 1, 1};
    return t;
}

struct Lib {
    AnimHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_rigvm_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    explicit Lib(const ages_space& space = anim_test::space_z_up_lh_cm())
    {
        host.space = space;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_rigvm_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Lib()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
    void add(ages_asset_id id, const Blob& blob)
    {
        CHECK(api->asset_register(ctx, id, blob.data, blob.size, AGES_ASSET_REG_COPY) == AGES_OK);
    }

    // Bones "b0".."bN-1" in a chain, 10 units apart along x.
    void chain(uint32_t bones, Blob& out)
    {
        std::vector<ages_rigvm_element_desc> e(bones);
        std::vector<char> names(bones * 16);
        for (uint32_t i = 0; i < bones; ++i) {
            snprintf(&names[i * 16], 16, "b%u", i);
            e[i] = {};
            e[i].name = &names[i * 16];
            e[i].kind = AGES_RIGVM_ELEMENT_BONE;
            e[i].parent = static_cast<int32_t>(i) - 1;
            e[i].initial_local = transform(i ? 10.0f : 0.0f, 0, 0);
            e[i].initial_value = transform(0, 0, 0);
        }
        ages_rigvm_hierarchy_desc d = {sizeof d, AGES_RIGVM_HIERARCHY_DESC_VERSION, bones, 0, e.data()};
        const ages_writer w = out.writer();
        CHECK(api->hierarchy_cook(ctx, &d, &w) == AGES_OK);
    }

    ages_rigvm_instance instance(ages_asset_id program, uint32_t max_instructions = 0)
    {
        ages_rigvm_instance_desc d = {};
        d.size = sizeof d;
        d.version = AGES_RIGVM_INSTANCE_DESC_VERSION;
        d.program = program;
        d.hierarchy = kHierarchy;
        d.seed = 7;
        d.max_instructions = max_instructions;
        ages_rigvm_instance out = {};
        CHECK(api->instance_create(ctx, &d, &out) == AGES_OK);
        return out;
    }

    // One frame for one instance; in and out are LOCAL poses.
    int32_t run(ages_rigvm_instance inst, const std::vector<ages_transform>& in, std::vector<ages_transform>& out)
    {
        out.assign(in.size(), transform(0, 0, 0));
        ages_rigvm_item item = {};
        item.inst = inst;
        item.in_local = in.data();
        item.out_local = out.data();
        item.root_to_world = transform(0, 0, 0);
        item.delta_time = 1.0f / 60.0f;
        item.bone_count = static_cast<uint32_t>(in.size());
        ages_rigvm_frame frame = {sizeof frame, AGES_RIGVM_FRAME_VERSION, 1, 0, &item};
        CHECK(api->frame_begin(ctx, &frame) == AGES_OK);
        api->evaluate_range(ctx, &frame, 0, 1, 0);
        CHECK(api->frame_end(ctx, &frame) == AGES_OK);
        return item.result;
    }
};

inline std::vector<ages_transform> rest_pose(uint32_t bones)
{
    std::vector<ages_transform> pose(bones);
    for (uint32_t i = 0; i < bones; ++i) pose[i] = transform(i ? 10.0f : 0.0f, 0, 0);
    return pose;
}

struct Graph {
    std::vector<ages_rigvm_node_desc> nodes;
    std::vector<ages_rigvm_link_desc> links;
    std::vector<ages_rigvm_default_desc> defaults;
    std::vector<ages_rigvm_variable_desc> variables;

    uint32_t node(const char* type, int32_t value_type = 0, uint32_t arg = 0)
    {
        const uint32_t index = static_cast<uint32_t>(nodes.size());
        nodes.push_back({ages_name_id(type), index + 1, value_type, arg, 0, 0});
        return index;
    }
    void link(uint32_t from, uint32_t from_pin, uint32_t to, uint32_t to_pin)
    {
        links.push_back({from, from_pin, to, to_pin});
    }
    void set(uint32_t node_index, uint32_t pin, int32_t type, const void* value, uint32_t bytes)
    {
        ages_rigvm_default_desc d = {node_index, pin, type, 0, {}};
        memcpy(d.value, value, bytes);
        defaults.push_back(d);
    }
    void set_int(uint32_t n, uint32_t pin, int32_t v) { set(n, pin, AGES_RIGVM_TYPE_INT, &v, 4); }
    // A rig.item node for bone `name`; its output is pin 2.
    uint32_t bone(const char* name)
    {
        const uint32_t n = node("rig.item");
        set_int(n, 0, AGES_RIGVM_ELEMENT_BONE);
        const uint32_t id = ages_name_id(name);
        set(n, 1, AGES_RIGVM_TYPE_NAME, &id, 4);
        return n;
    }
    ages_result compile(Lib& lib, Blob& out, std::vector<ages_rigvm_diagnostic>* diagnostics = nullptr) const
    {
        ages_rigvm_graph_desc d = {};
        d.size = sizeof d;
        d.version = AGES_RIGVM_GRAPH_DESC_VERSION;
        d.node_count = static_cast<uint32_t>(nodes.size());
        d.link_count = static_cast<uint32_t>(links.size());
        d.default_count = static_cast<uint32_t>(defaults.size());
        d.variable_count = static_cast<uint32_t>(variables.size());
        d.nodes = nodes.data();
        d.links = links.data();
        d.defaults = defaults.data();
        d.variables = variables.data();
        ages_rigvm_diagnostic found[32];
        uint32_t count = 0;
        const ages_writer w = out.writer();
        const ages_result r = lib.api->compile(lib.ctx, &d, found, 32, &count, &w);
        if (diagnostics) diagnostics->assign(found, found + (count < 32 ? count : 32));
        return r;
    }
};

// event.solve -> rig.set_transform(b0, local, (0,5,0)).
inline Graph set_root_graph()
{
    Graph g;
    const uint32_t solve = g.node("event.solve");
    const uint32_t item = g.bone("b0");
    const uint32_t set = g.node("rig.set_transform");
    g.link(solve, 0, set, 0);
    g.link(item, 2, set, 1);
    const ages_transform value = transform(0, 5, 0);
    g.set(set, 3, AGES_RIGVM_TYPE_TRANSFORM, &value, sizeof value);
    return g;
}

// Counts the iterations of a 5-step loop in the variable "count".
inline Graph loop_graph()
{
    Graph g;
    g.variables.push_back({"count", AGES_RIGVM_TYPE_INT, AGES_RIGVM_VARIABLE_PUBLIC, {}});
    const uint32_t solve = g.node("event.solve");
    const uint32_t loop = g.node("flow.for_loop");
    const uint32_t get = g.node("var.get", AGES_RIGVM_TYPE_INT, 0);
    const uint32_t add = g.node("math.int.add");
    const uint32_t set = g.node("var.set", AGES_RIGVM_TYPE_INT, 0);
    g.set_int(loop, 1, 5);
    g.set_int(add, 1, 1);
    g.link(solve, 0, loop, 0);
    g.link(loop, 4, set, 0);
    g.link(get, 0, add, 0);
    g.link(add, 2, set, 1);
    return g;
}

inline int32_t read_count(Lib& lib, ages_rigvm_instance inst)
{
    ages_rigvm_value v = {};
    v.inst = inst;
    v.name_id = ages_name_id("count");
    CHECK(lib.api->get_variables(lib.ctx, &v, 1) == AGES_OK);
    CHECK(v.type == AGES_RIGVM_TYPE_INT);
    return static_cast<int32_t>(v.value[0]);
}

}  // namespace rv_test

#endif
