// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Library context and the functions the table points at.
#ifndef AGES_RIGVM_CONTEXT_HPP
#define AGES_RIGVM_CONTEXT_HPP

#include "ages/animcore/registry.hpp"
#include "ages/core/array.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/rigvm/vm.hpp"
#include "hierarchy.hpp"

namespace ages {
namespace rigvm {

inline uint32_t type_bytes(int32_t type)
{
    switch (type) {
    case AGES_RIGVM_TYPE_BOOL:
    case AGES_RIGVM_TYPE_INT:
    case AGES_RIGVM_TYPE_FLOAT:
    case AGES_RIGVM_TYPE_NAME: return 4;
    case AGES_RIGVM_TYPE_VEC2:
    case AGES_RIGVM_TYPE_ITEM: return 8;
    case AGES_RIGVM_TYPE_VEC3: return 12;
    case AGES_RIGVM_TYPE_QUAT: return 16;
    case AGES_RIGVM_TYPE_TRANSFORM: return 48;
    default: return 0;
    }
}

// Per-asset data of a registered program.
struct ProgramAsset {
    uint16_t* functions;  // [node_count] index into ages_plugin_ctx::nodes
};

struct Instance {
    uint64_t id;
    ages_asset_id program;
    ages_asset_id hierarchy_id;
    uint64_t user_data;
    uint32_t seed;
    uint32_t max_instructions;
    uint32_t debug_flags;
    uint32_t evaluation;
    uint32_t needs_setup;
    uint32_t warnings;
    uint32_t frame_mark;     // duplicate detection in frame_begin
    ages::Rng rng;
    uint8_t* work;
    uint8_t* external;
    uint8_t* state;
    ages_rigvm_debug_node* debug;
    Hierarchy hierarchy;
    Hierarchy::Data data;
    void* memory;            // one block holding all of the above arrays
};

}  // namespace rigvm
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::anim::Space space;
    ages::anim::Registry registry;
    ages::HandlePool pool;
    ages::Array<ages::rigvm::Instance*> instances;  // by slot index, null when free
    ages::Array<const ages::rigvm::NodeDef*> nodes;
    ages::Array<uint32_t> node_ids;                 // type_id of nodes[i]
    uint32_t frame_serial;
};

namespace ages {
namespace rigvm {

inline Instance* find_instance(ages_plugin_ctx* ctx, ages_rigvm_instance handle)
{
    if (!ctx || !ctx->pool.valid(handle.id)) return nullptr;
    return ctx->instances[HandlePool::index(handle.id)];
}

// nodes.cpp
ages_result nodes_init(ages_plugin_ctx* ctx);
int32_t find_node(const ages_plugin_ctx* ctx, uint32_t type_id);  // -1 if unknown
ages_result AGES_CALL node_type_count(ages_plugin_ctx* ctx, uint32_t* out_count);
ages_result AGES_CALL node_type_info(ages_plugin_ctx* ctx, uint32_t index, ages_rigvm_node_type_info* out);
ages_result AGES_CALL node_type_pin(ages_plugin_ctx* ctx, uint32_t type_id, uint32_t pin,
                                    ages_rigvm_pin_info* out);

// assets.cpp
ages_result assets_init(ages_plugin_ctx* ctx);
ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size,
                                     uint32_t flags);
ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id);
ages_result AGES_CALL asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out);
ages_result AGES_CALL program_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_rigvm_program_info* out);

// instances.cpp
void destroy_instances(ages_plugin_ctx* ctx);
// Creates an instance in the pool slot `index` (state load and create).
Instance* make_instance(ages_plugin_ctx* ctx, uint32_t index, uint64_t id, ages_asset_id program,
                        ages_asset_id hierarchy, ages_result* result);
void reset_instance(ages_plugin_ctx* ctx, Instance& inst);
ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_rigvm_instance_desc* desc,
                                      ages_rigvm_instance* out);
ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_rigvm_instance inst);
ages_result AGES_CALL instance_reset(ages_plugin_ctx* ctx, ages_rigvm_instance inst);
ages_result AGES_CALL set_variables(ages_plugin_ctx* ctx, const ages_rigvm_value* values, uint32_t count);
ages_result AGES_CALL get_variables(ages_plugin_ctx* ctx, ages_rigvm_value* values, uint32_t count);
ages_result AGES_CALL set_controls(ages_plugin_ctx* ctx, const ages_rigvm_value* values, uint32_t count);
ages_result AGES_CALL get_controls(ages_plugin_ctx* ctx, ages_rigvm_value* values, uint32_t count);
ages_result AGES_CALL set_debug(ages_plugin_ctx* ctx, ages_rigvm_instance inst, uint32_t flags);
ages_result AGES_CALL program_variables(ages_plugin_ctx* ctx, ages_asset_id program,
                                        ages_rigvm_variable_info* out, uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL hierarchy_elements(ages_plugin_ctx* ctx, ages_asset_id hierarchy,
                                         ages_rigvm_element_info* out, uint32_t capacity, uint32_t* out_count);

// frame.cpp
ages_result AGES_CALL frame_begin(ages_plugin_ctx* ctx, ages_rigvm_frame* frame);
void AGES_CALL evaluate_range(ages_plugin_ctx* ctx, const ages_rigvm_frame* frame, uint32_t begin, uint32_t end,
                              uint32_t worker_index);
ages_result AGES_CALL frame_end(ages_plugin_ctx* ctx, ages_rigvm_frame* frame);
ages_result AGES_CALL get_transforms(ages_plugin_ctx* ctx, ages_rigvm_instance inst, int32_t space,
                                     const ages_rigvm_item_ref* elements, uint32_t count, ages_transform* out);
ages_result AGES_CALL debug_nodes(ages_plugin_ctx* ctx, ages_rigvm_instance inst, ages_rigvm_debug_node* out,
                                  uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL debug_pin(ages_plugin_ctx* ctx, ages_rigvm_instance inst, uint32_t node_id, uint32_t pin,
                                int32_t* out_type, uint32_t* out_value);

// compile/compile.cpp
ages_result AGES_CALL compile(ages_plugin_ctx* ctx, const ages_rigvm_graph_desc* desc,
                              ages_rigvm_diagnostic* diagnostics, uint32_t capacity, uint32_t* out_count,
                              const ages_writer* out);

// state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size);

}  // namespace rigvm
}  // namespace ages

#endif
