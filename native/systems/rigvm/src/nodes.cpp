// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The node library: the tables of epic/ and src/ joined, and its ABI queries.
#include <string.h>

#include "context.hpp"

namespace ages {
namespace rigvm {
namespace {

void copy_name(char* out, size_t capacity, const char* in)
{
    size_t i = 0;
    for (; i + 1 < capacity && in[i]; ++i) out[i] = in[i];
    memset(out + i, 0, capacity - i);
}

}  // namespace

ages_result nodes_init(ages_plugin_ctx* ctx)
{
    const NodeTable tables[] = {flow_nodes(), math_nodes(), sim_nodes(),
                                ik_nodes(),   hierarchy_nodes(), query_nodes()};
    for (const NodeTable& table : tables) {
        for (uint32_t i = 0; i < table.count; ++i) {
            const NodeDef& def = table.nodes[i];
            const uint32_t id = ages_name_id(def.name);
            // A duplicate name or an id collision is a bug in the library.
            if (def.pin_count > AGES_RIGVM_MAX_PINS || find_node(ctx, id) >= 0) return AGES_ERR_INTERNAL;
            if (!ctx->nodes.push(&def) || !ctx->node_ids.push(id)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return AGES_OK;
}

int32_t find_node(const ages_plugin_ctx* ctx, uint32_t type_id)
{
    for (uint32_t i = 0; i < ctx->node_ids.size(); ++i) {
        if (ctx->node_ids[i] == type_id) return static_cast<int32_t>(i);
    }
    return -1;
}

ages_result AGES_CALL node_type_count(ages_plugin_ctx* ctx, uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = ctx->nodes.size();
    return AGES_OK;
}

ages_result AGES_CALL node_type_info(ages_plugin_ctx* ctx, uint32_t index, ages_rigvm_node_type_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out) || index >= ctx->nodes.size()) return AGES_ERR_INVALID_ARG;
    const NodeDef& def = *ctx->nodes[index];
    out->size = sizeof(*out);
    out->version = AGES_RIGVM_NODE_TYPE_INFO_VERSION;
    out->type_id = ctx->node_ids[index];
    out->flags = def.flags;
    out->pin_count = def.pin_count;
    out->_pad0 = 0;
    copy_name(out->name, sizeof out->name, def.name);
    copy_name(out->category, sizeof out->category, def.category);
    return AGES_OK;
}

ages_result AGES_CALL node_type_pin(ages_plugin_ctx* ctx, uint32_t type_id, uint32_t pin,
                                    ages_rigvm_pin_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const int32_t index = find_node(ctx, type_id);
    if (index < 0 || pin >= ctx->nodes[index]->pin_count) return AGES_ERR_NOT_FOUND;
    const PinDef& def = ctx->nodes[index]->pins[pin];
    copy_name(out->name, sizeof out->name, def.name);
    out->type = def.type;
    out->direction = def.direction;
    out->flags = def.flags;
    out->_pad0 = 0;
    memcpy(out->default_value, def.default_value, sizeof out->default_value);
    return AGES_OK;
}

}  // namespace rigvm
}  // namespace ages
