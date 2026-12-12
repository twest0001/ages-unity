// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal declarations of the "texgraph" library.
#ifndef AGES_TG_INTERNAL_HPP
#define AGES_TG_INTERNAL_HPP

#include <string.h>

#include "ages/ages_texgraph.h"
#include "ages/core/core.hpp"

namespace ages {
namespace tg {

// ---- catalogue (catalog.cpp) ------------------------------------------------

enum OpId : uint32_t {
#define AGES_TG_OP(op, d, cat, ch, f) OP_##op,
#include "ages/ages_tg_catalog.def"
    OP_COUNT
};

constexpr uint32_t kOpVersion = 1;

struct PinDef {
    uint32_t op;
    int32_t pin_class;
    uint32_t slot;
    const char* key;
    const char* display;
    int32_t type;
    float def[4];
    float min_value, max_value;
    const char* enum_key;  // "none" or null: not an enum
    uint32_t flags;
};

struct OpEntry {
    const char* name;      // "ages.tg.blend"
    const char* display;
    const char* category;
    const char* kernel;    // "tg_blend"; "" for image and host ops
    int32_t channels_rule;
    uint32_t flags;
    uint32_t kind_id;
    uint32_t kernel_id;
    uint32_t first_pin;    // into pin_def(); inputs by slot, then params by slot
    uint32_t input_count;
    uint32_t param_count;
};

// Built once per context: the library has no static constructors.
struct Catalog {
    OpEntry ops[OP_COUNT];
    void build();
    uint32_t find(uint32_t kind_id) const;  // OP_COUNT when unknown
    const PinDef& pin(uint32_t op, uint32_t index) const;
    uint32_t pin_count(uint32_t op) const { return ops[op].input_count + ops[op].param_count; }
};

ages_result catalog_op_info(const Catalog& c, uint32_t op, ages_tg_op_info* out);
ages_result catalog_pin_info(const Catalog& c, uint32_t op, uint32_t pin, ages_tg_pin_info* out);
ages_result catalog_enum_entries(uint32_t enum_id, uint32_t first, uint32_t count, ages_tg_enum_entry* out,
                                 uint32_t* out_total);

// ---- graphs (graph_blob.cpp, graphs.cpp) -------------------------------------

struct Graph {
    uint64_t id;
    uint64_t* storage;  // aligned copy of the blob
    uint32_t* order;    // node indices, every edge source before its consumer
    const ages_tg_graph_header* header;
    const ages_tg_node_def* nodes;
    const ages_tg_binding_def* bindings;
    const ages_tg_param_def* params;
    const ages_tg_output_def* outputs;
    const ages_tg_literal_def* literals;
    const uint8_t* data;
    const char* strings;
};

struct Diagnostics {
    ages_tg_diagnostic* out;
    uint32_t capacity;
    uint32_t count;
    ages_result first_error;
    void add(uint64_t node_uid, ages_result code, uint32_t pin, const char* message);
};

// Copies and validates a blob. Returns the first error (also recorded in diags).
// *out_graph is set only on success and must be freed with free_graph.
ages_result parse_graph(const Catalog& c, const Host& host, const void* blob, uint64_t size, Diagnostics* diags,
                        Graph** out_graph);
void free_graph(const Host& host, Graph* g);
inline bool numeric_type(int32_t t) { return t >= AGES_TG_TYPE_FLOAT && t <= AGES_TG_TYPE_ENUM; }

struct Image {
    uint64_t id;
    ages_tg_image_desc desc;
};

// ---- instances (instance.cpp) -------------------------------------------------

struct Instance {
    explicit Instance(Host host) : values(host) {}
    uint64_t graph_id = 0;
    uint64_t user = 0;
    uint32_t seed = 0;
    int32_t log2_width = 0;   // 0 = the graph default
    int32_t log2_height = 0;
    uint64_t revision = 1;
    Array<ages_tg_param_value> values;  // graph parameter order
};

// Rebuilds `values` in the graph's parameter order, keeping values whose name id
// and type still match.
bool instance_rematch(const Host& host, Instance* inst, const Graph& g);

// ---- planning (plan.cpp) --------------------------------------------------------

struct Resource {
    uint32_t width, height;
    int32_t format;
    uint32_t pins;        // outstanding reads in the plan being built
    uint64_t hash;        // committed content, 0 = none
    uint64_t plan_hash;   // content in the plan being built, when last_use == its serial
    uint64_t last_use;    // plan serial
    uint32_t alive;
    uint32_t _pad;
};

struct Write {
    uint32_t resource;
    uint32_t first_pass;
    uint32_t end_pass;
    uint32_t _pad;
    uint64_t hash;
};

struct Plan {
    explicit Plan(Host host) : ops(host), passes(host), data(host), outputs(host), writes(host) {}
    bool open = false;
    uint64_t serial = 0;
    uint64_t instance = 0;
    uint64_t graph_id = 0;
    uint32_t committed = 0;
    Array<ages_tg_resource_op> ops;
    Array<ages_tg_pass> passes;
    Array<uint64_t> data;  // 8-byte aligned blocks
    Array<ages_tg_plan_output> outputs;
    Array<Write> writes;
};

uint32_t format_bytes(int32_t format);
uint32_t format_channels(int32_t format);
uint64_t resource_bytes(uint32_t width, uint32_t height, int32_t format);

}  // namespace tg
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(::ages::Host h)
        : host(h), graphs(h), images(h), instance_data(h), pool(h), plan(h)
    {
        instances.init(h, AGES_TG_MAX_INSTANCES);
        catalog.build();
    }
    ::ages::Host host;
    ::ages::tg::Catalog catalog;
    ::ages::Array<::ages::tg::Graph*> graphs;  // sorted by id
    ::ages::Array<::ages::tg::Image> images;   // sorted by id
    ::ages::HandlePool instances;
    ::ages::Array<::ages::tg::Instance*> instance_data;  // indexed by HandlePool::index
    ::ages::Array<::ages::tg::Resource> pool;            // indexed by resource id
    ::ages::tg::Plan plan;
    uint64_t budget = AGES_TG_DEFAULT_BUDGET_BYTES;
    uint32_t tile_log2 = AGES_TG_DEFAULT_TILE_LOG2;
    uint64_t next_serial = 1;

    ::ages::tg::Graph* graph(uint64_t id) const;                // null when unknown
    const ::ages::tg::Image* image(uint64_t id) const;          // null when unknown
    ::ages::tg::Instance* instance(ages_tg_instance h) const;   // null when stale
};

namespace ages {
namespace tg {

// graphs.cpp
ages_result AGES_CALL graph_diagnose(ages_plugin_ctx*, ages_cview, ages_tg_diagnostic*, uint32_t, uint32_t*);
ages_result AGES_CALL graph_register(ages_plugin_ctx*, uint64_t, ages_cview);
ages_result AGES_CALL graph_unregister(ages_plugin_ctx*, uint64_t);
ages_result AGES_CALL graph_info(ages_plugin_ctx*, uint64_t, ages_tg_graph_info*);
ages_result AGES_CALL graph_params(ages_plugin_ctx*, uint64_t, uint32_t, uint32_t, ages_tg_param_info*, uint32_t*);
ages_result AGES_CALL graph_outputs(ages_plugin_ctx*, uint64_t, uint32_t, uint32_t, ages_tg_output_info*, uint32_t*);
ages_result AGES_CALL image_register(ages_plugin_ctx*, uint64_t, const ages_tg_image_desc*);
ages_result AGES_CALL image_unregister(ages_plugin_ctx*, uint64_t);

// instance.cpp
ages_result AGES_CALL instance_create(ages_plugin_ctx*, const ages_tg_instance_desc*, ages_tg_instance*);
ages_result AGES_CALL instance_destroy(ages_plugin_ctx*, ages_tg_instance);
ages_result AGES_CALL instance_set_params(ages_plugin_ctx*, ages_tg_instance, const ages_tg_param_value*, uint32_t);
ages_result AGES_CALL instance_set_size(ages_plugin_ctx*, ages_tg_instance, int32_t, int32_t);
ages_result AGES_CALL instance_info(ages_plugin_ctx*, ages_tg_instance, ages_tg_instance_info*);
ages_result AGES_CALL instance_params(ages_plugin_ctx*, ages_tg_instance, uint32_t, uint32_t, ages_tg_param_value*,
                                      uint32_t*);

// plan.cpp
ages_result AGES_CALL plan_begin(ages_plugin_ctx*, ages_tg_instance, const ages_tg_plan_request*, ages_tg_plan_info*);
ages_result AGES_CALL plan_resource_ops(ages_plugin_ctx*, uint64_t, uint32_t, uint32_t, ages_tg_resource_op*);
ages_result AGES_CALL plan_passes(ages_plugin_ctx*, uint64_t, uint32_t, uint32_t, ages_tg_pass*);
ages_result AGES_CALL plan_data(ages_plugin_ctx*, uint64_t, const void**, uint64_t*);
ages_result AGES_CALL plan_outputs(ages_plugin_ctx*, uint64_t, uint32_t, uint32_t, ages_tg_plan_output*);
ages_result AGES_CALL plan_commit(ages_plugin_ctx*, uint64_t, uint32_t);
ages_result AGES_CALL plan_end(ages_plugin_ctx*, uint64_t, uint32_t);
ages_result AGES_CALL cache_set_budget(ages_plugin_ctx*, uint64_t, uint32_t);
ages_result AGES_CALL cache_info(ages_plugin_ctx*, ages_tg_cache_info*);
ages_result AGES_CALL cache_invalidate(ages_plugin_ctx*);

// state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx*, const ages_writer*);
ages_result AGES_CALL state_load(ages_plugin_ctx*, const void*, uint64_t);

// Copy items [first, first + count) of a list of `total`.
template <class T>
ages_result copy_range(const T* items, uint32_t total, uint32_t first, uint32_t count, T* out)
{
    if (first > total || count > total - first || (count && !out)) return AGES_ERR_INVALID_ARG;
    if (count) memcpy(out, items + first, size_t(count) * sizeof(T));
    return AGES_OK;
}

}  // namespace tg
}  // namespace ages

#endif
