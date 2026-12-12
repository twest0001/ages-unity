// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Graph passes through the public cook: copy kernels, loops, cycles and types.
#include <string.h>

#include "ages/ages_deform.h"
#include "tests/test_support.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

// Nodes are added in order; pins belong to the node added last.
struct Builder {
    char text[4096];
    uint32_t text_size = 0;
    ages_deform_node nodes[16] = {};
    ages_deform_pin pins[64] = {};
    ages_deform_link links[64] = {};
    ages_deform_graph graph = {1, AGES_DEFORM_GRAPH_UPDATE, 0, 0};
    uint32_t node_count = 0, pin_count = 0, link_count = 0;

    void str(const char* s, uint32_t* offset, uint32_t* length)
    {
        *offset = text_size;
        *length = static_cast<uint32_t>(strlen(s));
        CHECK(text_size + *length <= sizeof text);
        memcpy(text + text_size, s, *length);
        text_size += *length;
    }
    uint32_t node(int32_t kind, int32_t di = 0, const char* source = "", const char* domain = "")
    {
        ages_deform_node& n = nodes[node_count];
        n.id = node_count + 1;
        n.kind = kind;
        n.di = di;
        n.first_pin = pin_count;
        str(source, &n.source_offset, &n.source_length);
        str(domain, &n.domain_offset, &n.domain_length);
        return node_count++;
    }
    uint32_t pin(const char* name, int32_t direction, int32_t type = AGES_DEFORM_TYPE_FLOAT3)
    {
        ages_deform_pin& p = pins[pin_count];
        p.id = pin_count + 1;
        p.direction = direction;
        p.type = type;
        str(name, &p.name_offset, &p.name_length);
        str("Vertex", &p.domain_offset, &p.domain_length);
        ++nodes[node_count - 1].pin_count;
        return pin_count++;
    }
    uint32_t in(const char* name, int32_t type = AGES_DEFORM_TYPE_FLOAT3)
    {
        return pin(name, AGES_DEFORM_PIN_INPUT, type);
    }
    uint32_t out(const char* name) { return pin(name, AGES_DEFORM_PIN_OUTPUT); }
    void link(uint32_t from, uint32_t to) { links[link_count++] = {from, to}; }
    uint32_t mesh_positions()
    {
        node(AGES_DEFORM_NODE_INTERFACE, AGES_DEFORM_DI_MESH);
        return out("ReadPosition");
    }
    uint32_t output_position(int32_t type = AGES_DEFORM_TYPE_FLOAT3)
    {
        node(AGES_DEFORM_NODE_INTERFACE, AGES_DEFORM_DI_OUTPUT);
        return in("WritePosition", type);
    }
    uint32_t kernel() { return node(AGES_DEFORM_NODE_KERNEL, 0, "KERNEL { Out(Index, In(Index)); }", "Vertex"); }
};

struct Result {
    ages_result status;
    ages_deform_cooked_info info;
    int32_t first_error;
};

Result cook(const ages_deform_api* api, ages_plugin_ctx* ctx, Builder& b)
{
    ages_deform_graph_desc desc = {};
    desc.size = sizeof desc;
    desc.version = AGES_DEFORM_GRAPH_DESC_VERSION;
    b.graph.node_count = b.node_count;
    desc.graph_count = 1;
    desc.graphs = &b.graph;
    desc.node_count = b.node_count;
    desc.nodes = b.nodes;
    desc.pin_count = b.pin_count;
    desc.pins = b.pins;
    desc.link_count = b.link_count;
    desc.links = b.links;
    desc.text = b.text;
    desc.text_size = b.text_size;
    Result r = {};
    ages_deform_cooked cooked = {};
    r.status = api->cook(ctx, &desc, &cooked);
    CHECK(api->cooked_get_info(ctx, cooked, &r.info) == AGES_OK);
    ages_deform_diagnostic diagnostics[16];
    uint32_t count = 0;
    CHECK(api->cooked_get_diagnostics(ctx, cooked, diagnostics, 16, &count) == AGES_OK);
    for (uint32_t i = 0; i < count && i < 16; ++i) {
        if (diagnostics[i].severity != AGES_DEFORM_SEVERITY_ERROR) continue;
        r.first_error = diagnostics[i].code;
        break;
    }
    CHECK(api->cooked_destroy(ctx, cooked) == AGES_OK);
    return r;
}

}  // namespace

int main()
{
    TestHost host;
    const ages_plugin_desc* plugin = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(plugin);
    const ages_deform_api* api = static_cast<const ages_deform_api*>(plugin->api);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(plugin->init(&host.api, &ctx) == AGES_OK);

    // An interface feeding the output needs a copy kernel.
    {
        static Builder b;
        const uint32_t from = b.mesh_positions();
        b.link(from, b.output_position());
        const Result r = cook(api, ctx, b);
        CHECK(r.status == AGES_OK && r.info.kernel_count == 1 && r.info.dispatch_count == 1);
    }
    // Three iterations: the first reads the mesh, the other two share a kernel,
    // and a copy kernel writes the result out.
    {
        static Builder b;
        const uint32_t from = b.mesh_positions();
        const uint32_t entry = b.node(AGES_DEFORM_NODE_LOOP_ENTRY);
        const uint32_t entry_in = b.in("P");
        const uint32_t entry_out = b.out("P");
        b.kernel();
        const uint32_t in = b.in("In");
        const uint32_t out = b.out("Out");
        const uint32_t ret = b.node(AGES_DEFORM_NODE_LOOP_RETURN);
        const uint32_t ret_in = b.in("P");
        const uint32_t ret_out = b.out("P");
        b.nodes[entry].pair_node = ret;
        b.nodes[ret].pair_node = entry;
        b.nodes[ret].loop_count = 3;
        b.link(from, entry_in);
        b.link(entry_out, in);
        b.link(out, ret_in);
        b.link(ret_out, b.output_position());
        const Result r = cook(api, ctx, b);
        CHECK(r.status == AGES_OK);
        CHECK(r.info.dispatch_count == 4 && r.info.kernel_count == 3 && r.info.buffer_count == 2);
    }
    // Two kernels feeding each other.
    {
        static Builder b;
        b.kernel();
        const uint32_t a_in = b.in("In");
        const uint32_t a_out = b.out("Out");
        b.kernel();
        const uint32_t b_in = b.in("In");
        const uint32_t b_out = b.out("Out");
        b.link(a_out, b_in);
        b.link(b_out, a_in);
        b.link(a_out, b.output_position());
        const Result r = cook(api, ctx, b);
        CHECK(r.status == AGES_DEFORM_ERR_GRAPH && r.first_error == AGES_DEFORM_DIAG_CYCLE);
    }
    // Linked pins must have one type.
    {
        static Builder b;
        const uint32_t from = b.mesh_positions();
        b.link(from, b.output_position(AGES_DEFORM_TYPE_FLOAT4));
        const Result r = cook(api, ctx, b);
        CHECK(r.status == AGES_DEFORM_ERR_GRAPH && r.first_error == AGES_DEFORM_DIAG_TYPE);
    }

    plugin->shutdown(ctx);
    CHECK(host.live == 0);
    puts("deform compile: ok");
    return 0;
}
