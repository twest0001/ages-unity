// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame planner: setup runs once, a trigger runs once, reset runs setup
// again and asks for zeroed buffers, and a short output consumes nothing.
#include <string.h>

#include "ages/ages_deform.h"
#include "tests/test_support.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

// Three graphs over the mesh positions: setup and triggered each write a
// persistent buffer, update writes the output.
struct Graphs {
    char text[1024];
    uint32_t text_size = 0;
    ages_deform_graph graphs[3] = {{1, AGES_DEFORM_GRAPH_SETUP, 0, 3},
                                   {2, AGES_DEFORM_GRAPH_TRIGGERED, 3, 3},
                                   {3, AGES_DEFORM_GRAPH_UPDATE, 6, 2}};
    ages_deform_node nodes[8] = {};
    ages_deform_pin pins[10] = {};
    // By pin: read -> In and Out -> Value in both store graphs, then the copy.
    ages_deform_link links[5] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {8, 9}};
    ages_deform_resource resources[2] = {};
    ages_deform_graph_desc desc = {};

    void str(const char* s, uint32_t* offset, uint32_t* length)
    {
        *offset = text_size;
        *length = static_cast<uint32_t>(strlen(s));
        CHECK(text_size + *length <= sizeof text);
        memcpy(text + text_size, s, *length);
        text_size += *length;
    }
    void node(uint32_t at, int32_t kind, int32_t di, uint32_t first_pin, uint32_t pin_count)
    {
        nodes[at].id = at + 1;
        nodes[at].kind = kind;
        nodes[at].di = di;
        nodes[at].first_pin = first_pin;
        nodes[at].pin_count = pin_count;
    }
    void pin(uint32_t at, const char* name, int32_t direction)
    {
        pins[at].id = at + 1;
        pins[at].direction = direction;
        pins[at].type = AGES_DEFORM_TYPE_FLOAT3;
        str(name, &pins[at].name_offset, &pins[at].name_length);
        str("Vertex", &pins[at].domain_offset, &pins[at].domain_length);
    }
    // mesh.ReadPosition -> kernel -> resource `index`, from node `n` and pin `p`.
    void store_graph(uint32_t n, uint32_t p, uint32_t index)
    {
        node(n, AGES_DEFORM_NODE_INTERFACE, AGES_DEFORM_DI_MESH, p, 1);
        node(n + 1, AGES_DEFORM_NODE_KERNEL, 0, p + 1, 2);
        node(n + 2, AGES_DEFORM_NODE_RESOURCE, 0, p + 3, 1);
        nodes[n + 2].ref_index = index;
        str("KERNEL { Out(Index, In(Index)); }", &nodes[n + 1].source_offset, &nodes[n + 1].source_length);
        str("Vertex", &nodes[n + 1].domain_offset, &nodes[n + 1].domain_length);
        pin(p, "ReadPosition", AGES_DEFORM_PIN_OUTPUT);
        pin(p + 1, "In", AGES_DEFORM_PIN_INPUT);
        pin(p + 2, "Out", AGES_DEFORM_PIN_OUTPUT);
        pin(p + 3, "Value", AGES_DEFORM_PIN_INPUT);
    }
    Graphs()
    {
        const char* const names[2] = {"rest", "hit"};
        for (uint32_t i = 0; i < 2; ++i) {
            resources[i].id = i + 1;
            resources[i].type = AGES_DEFORM_TYPE_FLOAT3;
            resources[i].flags = AGES_DEFORM_RESOURCE_PERSISTENT;
            str(names[i], &resources[i].name_offset, &resources[i].name_length);
            str("Vertex", &resources[i].domain_offset, &resources[i].domain_length);
        }
        store_graph(0, 0, 0);
        store_graph(3, 4, 1);
        node(6, AGES_DEFORM_NODE_INTERFACE, AGES_DEFORM_DI_MESH, 8, 1);
        node(7, AGES_DEFORM_NODE_INTERFACE, AGES_DEFORM_DI_OUTPUT, 9, 1);
        pin(8, "ReadPosition", AGES_DEFORM_PIN_OUTPUT);
        pin(9, "WritePosition", AGES_DEFORM_PIN_INPUT);
        desc.size = sizeof desc;
        desc.version = AGES_DEFORM_GRAPH_DESC_VERSION;
        desc.graph_count = 3;
        desc.node_count = 8;
        desc.pin_count = 10;
        desc.link_count = 5;
        desc.resource_count = 2;
        desc.graphs = graphs;
        desc.nodes = nodes;
        desc.pins = pins;
        desc.links = links;
        desc.resources = resources;
        desc.text = text;
        desc.text_size = text_size;
    }
};

struct Bytes {
    uint8_t data[1 << 18];
    uint64_t size = 0;
};
ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    CHECK(b->size + size <= sizeof b->data);
    memcpy(b->data + b->size, data, size);
    b->size += size;
    return AGES_OK;
}

uint32_t plan(const ages_deform_api* api, ages_plugin_ctx* ctx, ages_deform_instance instance)
{
    static ages_deform_dispatch dispatches[8];
    static ages_deform_binding bindings[64];
    static uint8_t constants[8192];
    const ages_deform_frame frame = {sizeof frame, AGES_DEFORM_FRAME_VERSION, 0.0f, 0.016f, 1, 0};
    ages_deform_plan_counts counts = {};
    CHECK(api->frame_plan(ctx, &frame, &instance, 1, dispatches, 8, bindings, 64, constants, sizeof constants,
                          &counts) == AGES_OK);
    return counts.dispatch_count;
}

}  // namespace

int main()
{
    TestHost host;
    const ages_plugin_desc* plugin = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(plugin && plugin->api);
    const ages_deform_api* api = static_cast<const ages_deform_api*>(plugin->api);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(plugin->init(&host.api, &ctx) == AGES_OK);

    static Graphs g;
    ages_deform_cooked cooked = {};
    CHECK(api->cook(ctx, &g.desc, &cooked) == AGES_OK);
    static Bytes blob;
    const ages_writer writer = {&blob, append};
    CHECK(api->cooked_serialize(ctx, cooked, &writer) == AGES_OK);
    CHECK(api->cooked_destroy(ctx, cooked) == AGES_OK);
    CHECK(api->program_register(ctx, 1, blob.data, blob.size) == AGES_OK);

    const ages_vec3 positions[3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    const uint32_t indices[3] = {0, 1, 2};
    ages_deform_mesh_desc mesh = {};
    mesh.size = sizeof mesh;
    mesh.version = AGES_DEFORM_MESH_DESC_VERSION;
    mesh.vertex_count = 3;
    mesh.index_count = 3;
    mesh.positions = positions;
    mesh.indices = indices;
    CHECK(api->mesh_register(ctx, 1, &mesh) == AGES_OK);
    ages_deform_instance instance = {};
    CHECK(api->instance_create(ctx, 1, 1, &instance) == AGES_OK);

    // No output layout yet.
    const ages_deform_frame frame = {sizeof frame, AGES_DEFORM_FRAME_VERSION, 0.0f, 0.016f, 1, 0};
    ages_deform_plan_counts counts = {};
    CHECK(api->frame_plan(ctx, &frame, &instance, 1, nullptr, 0, nullptr, 0, nullptr, 0, &counts) ==
          AGES_DEFORM_ERR_NO_LAYOUT);
    const ages_deform_vertex_layout layout = {12, 0, AGES_DEFORM_NO_ATTRIBUTE, AGES_DEFORM_NO_ATTRIBUTE,
                                              AGES_DEFORM_NO_ATTRIBUTE, 0};
    CHECK(api->instance_set_output_layout(ctx, instance, &layout) == AGES_OK);

    CHECK(plan(api, ctx, instance) == 2);  // setup and update
    CHECK(plan(api, ctx, instance) == 1);

    CHECK(api->instance_trigger(ctx, instance, 99) == AGES_ERR_NOT_FOUND);
    CHECK(api->instance_trigger(ctx, instance, 2) == AGES_OK);
    // A short output keeps the trigger pending.
    CHECK(api->frame_plan(ctx, &frame, &instance, 1, nullptr, 0, nullptr, 0, nullptr, 0, &counts) ==
          AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(counts.dispatch_count == 2);
    CHECK(plan(api, ctx, instance) == 2);
    CHECK(plan(api, ctx, instance) == 1);

    ages_deform_buffer_desc buffers[2] = {};
    uint32_t count = 0;
    CHECK(api->instance_get_buffers(ctx, instance, buffers, 2, &count) == AGES_OK && count == 2);
    for (const ages_deform_buffer_desc& b : buffers) {
        CHECK(b.stride == 12 && b.count == 3);
        CHECK(b.flags == (AGES_DEFORM_BUFFER_PERSISTENT | AGES_DEFORM_BUFFER_ZERO_INIT));
    }
    const uint32_t before = buffers[0].data_version;
    CHECK(api->instance_reset(ctx, instance) == AGES_OK);
    CHECK(api->instance_get_buffers(ctx, instance, buffers, 2, &count) == AGES_OK);
    CHECK(buffers[0].data_version != before);
    CHECK(plan(api, ctx, instance) == 2);

    CHECK(api->instance_destroy(ctx, instance) == AGES_OK);
    plugin->shutdown(ctx);
    CHECK(host.live == 0);
    puts("deform plan: ok");
    return 0;
}
