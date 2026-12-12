// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The public table end to end: cook, register, mesh, instance, plan, state, and
// the error paths. Links the system's objects directly.
#include <string.h>

#include "ages/ages_deform.h"
#include "tests/test_support.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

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

// Mesh position -> kernel (scaled by a variable) -> output position.
struct Graph {
    char text[1024];
    uint32_t text_size = 0;
    ages_deform_graph graph = {1, AGES_DEFORM_GRAPH_UPDATE, 0, 4};
    ages_deform_node nodes[4] = {};
    ages_deform_pin pins[6] = {};
    ages_deform_link links[3] = {{0, 1}, {4, 2}, {3, 5}};
    ages_deform_variable variable = {};
    ages_deform_graph_desc desc = {};

    void str(const char* s, uint32_t* offset, uint32_t* length)
    {
        *offset = text_size;
        *length = static_cast<uint32_t>(strlen(s));
        memcpy(text + text_size, s, *length);
        text_size += *length;
    }
    void pin(uint32_t at, const char* name, int32_t direction, int32_t type, const char* domain)
    {
        pins[at].id = at + 1;
        pins[at].direction = direction;
        pins[at].type = type;
        str(name, &pins[at].name_offset, &pins[at].name_length);
        str(domain, &pins[at].domain_offset, &pins[at].domain_length);
    }
    void node(uint32_t at, int32_t kind, int32_t di, uint32_t first_pin, uint32_t pin_count)
    {
        nodes[at].id = at + 1;
        nodes[at].kind = kind;
        nodes[at].di = di;
        nodes[at].first_pin = first_pin;
        nodes[at].pin_count = pin_count;
    }
    Graph()
    {
        node(0, AGES_DEFORM_NODE_INTERFACE, AGES_DEFORM_DI_MESH, 0, 1);
        node(1, AGES_DEFORM_NODE_KERNEL, 0, 1, 3);
        node(2, AGES_DEFORM_NODE_VARIABLE, 0, 4, 1);
        node(3, AGES_DEFORM_NODE_INTERFACE, AGES_DEFORM_DI_OUTPUT, 5, 1);
        str("KERNEL { Out(Index, In(Index) * Scale()); }", &nodes[1].source_offset, &nodes[1].source_length);
        str("Vertex", &nodes[1].domain_offset, &nodes[1].domain_length);
        pin(0, "ReadPosition", AGES_DEFORM_PIN_OUTPUT, AGES_DEFORM_TYPE_FLOAT3, "Vertex");
        pin(1, "In", AGES_DEFORM_PIN_INPUT, AGES_DEFORM_TYPE_FLOAT3, "Vertex");
        pin(2, "Scale", AGES_DEFORM_PIN_INPUT, AGES_DEFORM_TYPE_FLOAT, "");
        pin(3, "Out", AGES_DEFORM_PIN_OUTPUT, AGES_DEFORM_TYPE_FLOAT3, "Vertex");
        pin(4, "Value", AGES_DEFORM_PIN_OUTPUT, AGES_DEFORM_TYPE_FLOAT, "");
        pin(5, "WritePosition", AGES_DEFORM_PIN_INPUT, AGES_DEFORM_TYPE_FLOAT3, "Vertex");
        variable.name_id = 7;
        variable.type = AGES_DEFORM_TYPE_FLOAT;
        str("scale", &variable.name_offset, &variable.name_length);
        variable.value[0] = 2.0f;
        desc.size = sizeof desc;
        desc.version = AGES_DEFORM_GRAPH_DESC_VERSION;
        desc.graph_count = 1;
        desc.node_count = 4;
        desc.pin_count = 6;
        desc.link_count = 3;
        desc.variable_count = 1;
        desc.graphs = &graph;
        desc.nodes = nodes;
        desc.pins = pins;
        desc.links = links;
        desc.variables = &variable;
        desc.text = text;
        desc.text_size = text_size;
    }
};

const ages_vec3 kPositions[3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
const ages_vec3 kNormals[3] = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
const uint32_t kIndices[3] = {0, 1, 2};

ages_deform_mesh_desc triangle()
{
    ages_deform_mesh_desc m = {};
    m.size = sizeof m;
    m.version = AGES_DEFORM_MESH_DESC_VERSION;
    m.vertex_count = 3;
    m.index_count = 3;
    m.positions = kPositions;
    m.normals = kNormals;
    m.indices = kIndices;
    return m;
}

struct Plan {
    ages_deform_dispatch dispatches[8];
    ages_deform_binding bindings[64];
    uint8_t constants[4096];
    ages_deform_plan_counts counts;
};

void plan(const ages_deform_api* api, ages_plugin_ctx* ctx, ages_deform_instance instance, Plan& p)
{
    const ages_deform_frame frame = {sizeof frame, AGES_DEFORM_FRAME_VERSION, 1.0f, 0.016f, 1, 0};
    memset(&p, 0, sizeof p);
    CHECK(api->frame_plan(ctx, &frame, &instance, 1, nullptr, 0, nullptr, 0, nullptr, 0, &p.counts) ==
          AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(p.counts.dispatch_count == 1 && p.counts.constant_bytes > 0);
    CHECK(api->frame_plan(ctx, &frame, &instance, 1, p.dispatches, 8, p.bindings, 64, p.constants, 4096,
                          &p.counts) == AGES_OK);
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

    static Graph graph;
    ages_deform_cooked cooked = {};
    CHECK(api->cook(ctx, &graph.desc, &cooked) == AGES_OK);
    ages_deform_cooked_info info = {};
    CHECK(api->cooked_get_info(ctx, cooked, &info) == AGES_OK);
    CHECK(info.error_count == 0 && info.kernel_count == 1 && info.dispatch_count == 1);
    static Bytes blob;
    const ages_writer writer = {&blob, append};
    CHECK(api->cooked_serialize(ctx, cooked, &writer) == AGES_OK);
    CHECK(blob.size == info.blob_size);
    CHECK(api->cooked_destroy(ctx, cooked) == AGES_OK);
    CHECK(api->cooked_destroy(ctx, cooked) == AGES_ERR_NOT_FOUND);

    // Errors keep a handle with diagnostics.
    static Graph bad;
    bad.links[1].from_pin = 3;  // the kernel feeds itself, and float3 into float
    CHECK(api->cook(ctx, &bad.desc, &cooked) == AGES_DEFORM_ERR_GRAPH);
    uint32_t diagnostics = 0;
    CHECK(api->cooked_get_diagnostics(ctx, cooked, nullptr, 0, &diagnostics) == AGES_OK && diagnostics > 0);
    CHECK(api->cooked_serialize(ctx, cooked, &writer) == AGES_ERR_STATE);
    CHECK(api->cooked_destroy(ctx, cooked) == AGES_OK);

    CHECK(api->program_register(ctx, 1, blob.data, blob.size) == AGES_OK);
    // Damaged and truncated blobs are rejected, never followed.
    static Bytes damaged;
    for (uint64_t i = 0; i < blob.size; i += 7) {
        memcpy(damaged.data, blob.data, blob.size);
        damaged.data[i] ^= 0x5A;
        CHECK(api->program_register(ctx, 2, damaged.data, blob.size) != AGES_OK);
        CHECK(api->program_register(ctx, 2, blob.data, i) != AGES_OK);
    }

    const ages_deform_mesh_desc mesh = triangle();
    CHECK(api->mesh_register(ctx, 1, &mesh) == AGES_OK);
    ages_deform_instance instance = {};
    CHECK(api->instance_create(ctx, 1, 1, &instance) == AGES_OK);
    CHECK(api->program_unregister(ctx, 1) == AGES_ERR_STATE);
    CHECK(api->mesh_unregister(ctx, 1) == AGES_ERR_STATE);
    const ages_deform_vertex_layout layout = {24, 0, 12, AGES_DEFORM_NO_ATTRIBUTE, AGES_DEFORM_NO_ATTRIBUTE, 0};
    CHECK(api->instance_set_output_layout(ctx, instance, &layout) == AGES_OK);
    const uint32_t name = 7;
    const float value[16] = {3.0f};
    CHECK(api->instance_set_variables(ctx, instance, &name, value, 1) == AGES_OK);
    static Plan first;
    plan(api, ctx, instance, first);
    CHECK(first.dispatches[0].groups[0] == 1 && first.dispatches[0].binding_count >= 2);

    static Bytes state;
    const ages_writer state_writer = {&state, append};
    CHECK(plugin->state_save(ctx, &state_writer) == AGES_OK);
    ages_plugin_ctx* second = nullptr;
    CHECK(plugin->init(&host.api, &second) == AGES_OK);
    CHECK(plugin->state_load(second, state.data, state.size) != AGES_OK);  // nothing registered yet
    CHECK(api->program_register(second, 1, blob.data, blob.size) == AGES_OK);
    CHECK(api->mesh_register(second, 1, &mesh) == AGES_OK);
    CHECK(plugin->state_load(second, state.data, state.size) == AGES_OK);
    static Plan again;
    plan(api, second, instance, again);
    CHECK(memcmp(first.constants, again.constants, first.counts.constant_bytes) == 0);

    CHECK(api->instance_destroy(ctx, instance) == AGES_OK);
    CHECK(api->instance_destroy(ctx, instance) != AGES_OK);
    plugin->shutdown(second);
    plugin->shutdown(ctx);
    CHECK(host.live == 0);
    puts("deform api: ok");
    return 0;
}
