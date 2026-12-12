// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the texgraph tests: a leak-counting host, a plugin fixture, a graph
// blob builder and a plan executor that checks every pass against the contract.
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "ages/ages_texgraph.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                                 \
    do {                                                                                         \
        if (!(c)) {                                                                              \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c);  \
            ++test::g_failures;                                                                  \
        }                                                                                        \
    } while (0)

template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int done() { return g_failures ? 1 : 0; }

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 32)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(size_t(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    ++g_live;
    return reinterpret_cast<void*>(p);
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(static_cast<void**>(p)[-1]);
}
inline void AGES_CALL log_line(void*, int32_t level, const char* system, const char* msg)
{
    if (level >= AGES_LOG_ERROR) printf("  [%s] %s\n", system, msg);
}

struct Fixture {
    ages_space space = {};
    ages_host_api host = {};
    const ages_plugin_desc* desc = nullptr;
    const ages_tg_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    Fixture()
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 1, 0};
        space.forward = {0, 0, 1};
        space.right = {1, 0, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 1.0f;
        host.size = sizeof(host);
        host.version = AGES_HOST_API_VERSION;
        host.space = &space;
        host.mem_alloc = mem_alloc;
        host.mem_free = mem_free;
        host.log = log_line;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        api = static_cast<const ages_tg_api*>(desc->api);
        CHECK(desc->init(&host, &ctx) == AGES_OK);
    }
    ~Fixture() { desc->shutdown(ctx); }
    Fixture(const Fixture&) = delete;
};

struct Value {
    float v[4];
};

// Writes the blob of ages_texgraph.h.
struct Graph {
    std::vector<ages_tg_node_def> nodes;
    std::vector<std::vector<ages_tg_binding_def>> binds;
    std::vector<ages_tg_param_def> params;
    std::vector<ages_tg_output_def> outputs;
    std::vector<ages_tg_literal_def> literals;
    std::string strings = std::string(1, '\0');
    int32_t log2 = 4;
    int32_t format = AGES_TG_FORMAT_AUTO;  // graph default: sets the precision

    uint32_t node(const char* op)
    {
        ages_tg_node_def n = {};
        n.uid = nodes.size() + 1;
        n.op_kind = ages_name_id((std::string("ages.tg.") + op).c_str());
        n.op_version = 1;
        nodes.push_back(n);
        binds.emplace_back();
        return uint32_t(nodes.size() - 1);
    }
    ages_tg_binding_def& bind(uint32_t n, uint32_t pin)
    {
        if (binds[n].size() <= pin) binds[n].resize(pin + 1, ages_tg_binding_def{});
        return binds[n][pin];
    }
    void edge(uint32_t n, uint32_t pin, uint32_t source) { bind(n, pin) = {AGES_TG_BIND_EDGE, source, 0, 0}; }
    void literal(uint32_t n, uint32_t pin, int32_t type, Value value)
    {
        ages_tg_literal_def l = {};
        l.type = type;
        l.count = 1;
        memcpy(l.value, value.v, 16);
        literals.push_back(l);
        bind(n, pin) = {AGES_TG_BIND_LITERAL, uint32_t(literals.size() - 1), 0, 0};
    }
    uint32_t string(const char* s)
    {
        const uint32_t at = uint32_t(strings.size());
        strings += s;
        strings += '\0';
        return at;
    }
    // Exposes a parameter and binds it to `pin` of node n.
    void param(uint32_t n, uint32_t pin, const char* name, int32_t type, Value def)
    {
        ages_tg_param_def p = {};
        p.name_id = ages_name_id(name);
        p.name_str = string(name);
        p.type = type;
        memcpy(p.def_value, def.v, 16);
        p.def_literal = AGES_TG_NONE;
        params.push_back(p);
        bind(n, pin) = {AGES_TG_BIND_PARAM, uint32_t(params.size() - 1), 0, 0};
    }
    void output(const char* name, uint32_t n)
    {
        ages_tg_output_def o = {};
        o.name_id = ages_name_id(name);
        o.name_str = string(name);
        o.node = n;
        outputs.push_back(o);
    }

    std::vector<uint8_t> build() const
    {
        std::vector<uint8_t> body;
        const auto append = [&](const void* p, size_t bytes) {
            if (bytes) body.insert(body.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + bytes);
        };
        const auto pad = [&] { body.resize((body.size() + 7) & ~size_t(7), 0); };
        uint32_t binding_count = 0;
        for (size_t i = 0; i < nodes.size(); ++i) {
            ages_tg_node_def n = nodes[i];
            n.binding_begin = binding_count;
            n.binding_count = uint32_t(binds[i].size());
            binding_count += n.binding_count;
            append(&n, sizeof(n));
        }
        pad();
        for (const auto& list : binds) append(list.data(), list.size() * sizeof(ages_tg_binding_def));
        pad();
        append(params.data(), params.size() * sizeof(ages_tg_param_def));
        pad();
        append(outputs.data(), outputs.size() * sizeof(ages_tg_output_def));
        pad();
        append(literals.data(), literals.size() * sizeof(ages_tg_literal_def));
        pad();
        append(strings.data(), strings.size());
        pad();

        ages_tg_graph_header h = {};
        h.magic = AGES_TG_GRAPH_MAGIC;
        h.version = AGES_TG_GRAPH_VERSION;
        h.header_size = sizeof(h);
        h.total_size = uint32_t(sizeof(h) + body.size());
        h.content_hash = hash(body.data(), body.size());
        h.node_count = uint32_t(nodes.size());
        h.binding_count = binding_count;
        h.param_count = uint32_t(params.size());
        h.output_count = uint32_t(outputs.size());
        h.literal_count = uint32_t(literals.size());
        h.string_bytes = uint32_t(strings.size());
        h.default_format = format;
        h.default_log2_width = log2;
        h.default_log2_height = log2;
        std::vector<uint8_t> blob(sizeof(h) + body.size());
        memcpy(blob.data(), &h, sizeof(h));
        if (!body.empty()) memcpy(blob.data() + sizeof(h), body.data(), body.size());
        return blob;
    }
    static uint64_t hash(const uint8_t* p, size_t n)
    {
        uint64_t h = 14695981039346656037ull;
        for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
        return h;
    }
};

inline ages_cview view(const std::vector<uint8_t>& blob)
{
    ages_cview v = {};
    v.data = blob.data();
    v.count = blob.size();
    v.stride = 1;
    return v;
}

inline ages_tg_instance instantiate(Fixture& fx, const Graph& g, uint64_t graph_id = 1)
{
    const std::vector<uint8_t> blob = g.build();
    CHECK(fx.api->graph_register(fx.ctx, graph_id, view(blob)) == AGES_OK);
    ages_tg_instance_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_TG_INSTANCE_DESC_VERSION;
    d.graph_id = graph_id;
    ages_tg_instance instance = {};
    CHECK(fx.api->instance_create(fx.ctx, &d, &instance) == AGES_OK);
    return instance;
}

// Stands in for the GPU: a texture is "written" once a pass has targeted it.
struct Gpu {
    struct Texture {
        uint32_t width, height;
        bool written;
    };
    std::map<uint32_t, Texture> textures;

    ages_result begin(Fixture& fx, ages_tg_instance instance, ages_tg_plan_info* info)
    {
        ages_tg_plan_request request = {};
        request.size = sizeof(request);
        request.version = AGES_TG_PLAN_REQUEST_VERSION;
        *info = {};
        info->size = sizeof(*info);
        info->version = AGES_TG_PLAN_INFO_VERSION;
        return fx.api->plan_begin(fx.ctx, instance, &request, info);
    }

    // Plans, runs `step` passes per commit, ends. Returns the plan info.
    ages_tg_plan_info run(Fixture& fx, ages_tg_instance instance, uint32_t step = 1000000,
                          std::vector<ages_tg_pass>* out_passes = nullptr)
    {
        ages_tg_plan_info info;
        CHECK(begin(fx, instance, &info) == AGES_OK);
        if (!info.serial) return info;
        std::vector<ages_tg_resource_op> ops(info.resource_op_count);
        if (!ops.empty())
            CHECK(fx.api->plan_resource_ops(fx.ctx, info.serial, 0, uint32_t(ops.size()), ops.data()) == AGES_OK);
        for (const ages_tg_resource_op& op : ops) {
            if (op.kind == AGES_TG_RESOURCE_DESTROY) {
                CHECK(textures.erase(op.resource_id) == 1);
            } else {
                CHECK(!textures.count(op.resource_id));
                CHECK(op.format != AGES_TG_FORMAT_AUTO);
                textures[op.resource_id] = {op.width, op.height, false};
            }
        }
        std::vector<ages_tg_pass> passes(info.pass_count);
        if (!passes.empty())
            CHECK(fx.api->plan_passes(fx.ctx, info.serial, 0, uint32_t(passes.size()), passes.data()) == AGES_OK);
        const void* data = nullptr;
        uint64_t size = 0;
        CHECK(fx.api->plan_data(fx.ctx, info.serial, &data, &size) == AGES_OK);
        for (uint32_t i = 0; i < passes.size(); ++i) {
            const ages_tg_pass& p = passes[i];
            CHECK(textures.count(p.output) == 1);
            Texture& out = textures[p.output];
            CHECK(p.width == out.width && p.height == out.height);
            CHECK(p.tile_x + p.tile_width <= p.width && p.tile_y + p.tile_height <= p.height);
            CHECK(uint64_t(p.data_offset) + p.data_size <= size && (p.data_offset & 7u) == 0);
            for (uint32_t k = 0; k < p.input_count; ++k) {
                if (p.inputs[k] == AGES_TG_NONE) continue;
                CHECK(p.inputs[k] != p.output);
                CHECK(textures.count(p.inputs[k]) == 1 && textures[p.inputs[k]].written);
            }
            out.written = true;
            if ((i + 1) % step == 0) CHECK(fx.api->plan_commit(fx.ctx, info.serial, i + 1) == AGES_OK);
        }
        CHECK(fx.api->plan_commit(fx.ctx, info.serial, info.pass_count) == AGES_OK);
        std::vector<ages_tg_plan_output> outputs(info.output_count);
        if (!outputs.empty())
            CHECK(fx.api->plan_outputs(fx.ctx, info.serial, 0, uint32_t(outputs.size()), outputs.data()) == AGES_OK);
        for (const ages_tg_plan_output& o : outputs)
            CHECK(textures.count(o.resource_id) == 1 && textures[o.resource_id].written);
        CHECK(fx.api->plan_end(fx.ctx, info.serial, 0) == AGES_OK);
        if (out_passes) *out_passes = passes;
        return info;
    }
};

// constant -> invert -> output
inline Graph chain()
{
    Graph g;
    const uint32_t c = g.node("constant");
    g.literal(c, 0, AGES_TG_TYPE_COLOR, {{0.25f, 0.5f, 0.75f, 1}});
    const uint32_t i = g.node("invert");
    g.edge(i, 0, c);
    g.output("Out", i);
    return g;
}

}  // namespace test
