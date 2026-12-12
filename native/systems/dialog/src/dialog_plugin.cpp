// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The "dialog" plugin: descriptor, function table, argument checks, handles and
// the asset registry. The walk through a conversation is in epic/dialog_flow.cpp,
// state save/load in dialog_state.cpp.

#include <stdint.h>
#include <string.h>

#include "ages/ages_dialog.h"
#include "ages/core/core.hpp"

#include "src/dialog_internal.hpp"

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

struct ages_plugin_ctx {
    ages::dialog::World world;
};

namespace ages {
namespace dialog {

Instance* instance_alloc(World& world)
{
    Instance* inst = world.host.alloc<Instance>(1, AGES_MEM_STATE);
    if (inst) memset(static_cast<void*>(inst), 0, sizeof(*inst));
    return inst;
}

void clear_instances(World& world)
{
    for (uint32_t i = 0; i < world.slots.size(); ++i)
        if (world.slots[i]) world.host.free(world.slots[i]);
    world.slots.clear();
    world.instances.clear();
}

}  // namespace dialog
}  // namespace ages

namespace {

using ages::Host;
using ages::Rng;
using ages::dialog::Asset;
using ages::dialog::AssetView;
using ages::dialog::Flow;
using ages::dialog::Instance;
using ages::dialog::World;

constexpr const char* kSystem = "dialog";
constexpr uint64_t kMaxAssetBytes = 16u << 20; // above the largest blob the limits allow

Instance* get(World& w, ages_dialog_instance h)
{
    return w.instances.valid(h.id) ? w.slots[ages::HandlePool::index(h.id)] : nullptr;
}

bool waiting(const Instance& inst)
{
    return inst.status == AGES_DIALOG_STATUS_WAITING_CHOICE || inst.status == AGES_DIALOG_STATUS_WAITING_HOST;
}

// Give the instance the variable table of `view`, keeping values of variables it
// already has by name.
void remap_vars(Instance& inst, const AssetView& view)
{
    uint32_t values[AGES_DIALOG_MAX_VARS];
    const uint32_t count = view.header->var_count;
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t slot = ages::dialog::var_slot(inst, view, i);
        values[i] = slot >= 0 && inst.var_types[slot] == view.vars[i].type ? inst.vars[slot]
                                                                           : view.vars[i].default_bits;
    }
    memset(inst.var_names, 0, sizeof(inst.var_names));
    memset(inst.var_types, 0, sizeof(inst.var_types));
    memset(inst.vars, 0, sizeof(inst.vars));
    for (uint32_t i = 0; i < count; ++i) {
        inst.var_names[i] = view.vars[i].name_id;
        inst.var_types[i] = view.vars[i].type;
        inst.vars[i] = values[i];
    }
    inst.var_count = count;
}

// ---- assets ----------------------------------------------------------------

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob)
{
    if (!ctx || !blob.data || blob.stride != 1 || blob.count == 0 || blob.count > kMaxAssetBytes)
        return AGES_ERR_INVALID_ARG;
    World& w = ctx->world;

    Asset asset = {};
    asset.asset_id = asset_id;
    asset.size = uint32_t(blob.count);
    asset.bytes = static_cast<uint8_t*>(w.host.alloc_bytes(blob.count, 8, AGES_MEM_ASSET));
    if (!asset.bytes) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(asset.bytes, blob.data, size_t(blob.count));

    const char* why = "";
    const ages_result r = ages::dialog::asset_parse(asset.bytes, asset.size, &asset.view, &why);
    if (r != AGES_OK) {
        w.host.logf(AGES_LOG_ERROR, kSystem, "asset %llu rejected: %s", static_cast<unsigned long long>(asset_id), why);
        w.host.free(asset.bytes);
        return r;
    }

    uint32_t at = 0;
    while (at < w.assets.size() && w.assets[at].asset_id < asset_id)
        ++at;
    if (at < w.assets.size() && w.assets[at].asset_id == asset_id) {
        w.host.free(w.assets[at].bytes);
        w.assets[at] = asset;
        for (uint32_t i = 0; i < w.slots.size(); ++i)
            if (w.slots[i] && w.slots[i]->asset_id == asset_id) remap_vars(*w.slots[i], asset.view);
        return AGES_OK;
    }
    if (w.assets.size() >= AGES_DIALOG_MAX_ASSETS || !w.assets.resize(w.assets.size() + 1)) {
        w.host.free(asset.bytes);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = w.assets.size() - 1; i > at; --i)
        w.assets[i] = w.assets[i - 1];
    w.assets[at] = asset;
    return AGES_OK;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World& w = ctx->world;
    if (!ages::dialog::find_asset(w, asset_id)) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < w.slots.size(); ++i) {
        const Instance* inst = w.slots[i];
        if (inst && waiting(*inst) && (inst->asset_id == asset_id || inst->current.node.asset_id == asset_id))
            return AGES_ERR_STATE;
    }
    uint32_t at = 0;
    while (w.assets[at].asset_id != asset_id)
        ++at;
    w.host.free(w.assets[at].bytes);
    for (uint32_t i = at + 1; i < w.assets.size(); ++i)
        w.assets[i - 1] = w.assets[i];
    w.assets.resize(w.assets.size() - 1);
    return AGES_OK;
}

// ---- instances -------------------------------------------------------------

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, uint64_t asset_id, uint64_t user, uint64_t seed,
                                      ages_dialog_instance* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    World& w = ctx->world;
    const Asset* asset = ages::dialog::find_asset(w, asset_id);
    if (!asset) return AGES_ERR_NOT_FOUND;

    Instance* inst = ages::dialog::instance_alloc(w);
    if (!inst) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = w.instances.alloc();
    if (id == AGES_NULL_ID || (w.slots.size() < w.instances.slot_count() && !w.slots.resize(w.instances.slot_count()))) {
        if (id != AGES_NULL_ID) w.instances.free(id);
        w.host.free(inst);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w.slots[ages::HandlePool::index(id)] = inst;

    inst->asset_id = asset_id;
    inst->user = user;
    const Rng rng(seed);
    memcpy(inst->rng, rng.s, sizeof(inst->rng));
    remap_vars(*inst, asset->view);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_dialog_instance h)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World& w = ctx->world;
    Instance* inst = get(w, h);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    w.slots[ages::HandlePool::index(h.id)] = nullptr;
    w.instances.free(h.id);
    w.host.free(inst);
    return AGES_OK;
}

ages_result AGES_CALL vars_write(ages_plugin_ctx* ctx, const ages_dialog_var_write* writes, uint32_t count)
{
    if (!ctx || (count && !writes)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Instance* inst = get(ctx->world, writes[i].inst);
        ages_result r = AGES_OK;
        if (!inst) r = AGES_ERR_INVALID_HANDLE;
        else if (writes[i].index >= inst->var_count) r = AGES_ERR_INVALID_ARG;
        else inst->vars[writes[i].index] = writes[i].bits;
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL vars_read(ages_plugin_ctx* ctx, ages_dialog_instance h, uint32_t first, uint32_t count,
                                uint32_t* out_bits)
{
    if (!ctx || (count && !out_bits)) return AGES_ERR_INVALID_ARG;
    const Instance* inst = get(ctx->world, h);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (first > inst->var_count || count > inst->var_count - first) return AGES_ERR_INVALID_ARG;
    if (count) memcpy(out_bits, inst->vars + first, count * sizeof(uint32_t));
    return AGES_OK;
}

// ---- calls that write commands ---------------------------------------------

ages_result open_flow(ages_plugin_ctx* ctx, ages_dialog_instance h, const ages_view* commands, uint32_t* out_count,
                      Flow* f)
{
    if (!ctx || !commands || !commands->data || !out_count || commands->stride != sizeof(ages_dialog_cmd))
        return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    Instance* inst = get(ctx->world, h);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (commands->count < AGES_DIALOG_MAX_CMDS) return AGES_ERR_BUFFER_TOO_SMALL;
    *f = {};
    f->world = &ctx->world;
    f->inst = inst;
    f->id = h;
    f->cmds.out = static_cast<ages_dialog_cmd*>(commands->data);
    f->cmds.capacity = AGES_DIALOG_MAX_CMDS;
    return AGES_OK;
}

bool current_node_exists(const World& w, const Instance& inst)
{
    const Asset* a = ages::dialog::find_asset(w, inst.current.node.asset_id);
    return a && ages::dialog::find_node(a->view, inst.current.node.node_id);
}

ages_result AGES_CALL start(ages_plugin_ctx* ctx, ages_dialog_instance h, uint32_t entry_id, uint32_t identifier_id,
                            const ages_view* commands, uint32_t* out_count)
{
    Flow f;
    const ages_result r = open_flow(ctx, h, commands, out_count, &f);
    if (r != AGES_OK) return r;
    if (waiting(*f.inst)) return AGES_ERR_STATE;
    ages::dialog::flow_start(f, entry_id, identifier_id);
    *out_count = f.cmds.count;
    return AGES_OK;
}

ages_result AGES_CALL choose(ages_plugin_ctx* ctx, ages_dialog_instance h, uint32_t serial, uint32_t choice_index,
                             const ages_view* commands, uint32_t* out_count)
{
    Flow f;
    ages_result r = open_flow(ctx, h, commands, out_count, &f);
    if (r != AGES_OK) return r;
    if (f.inst->status != AGES_DIALOG_STATUS_WAITING_CHOICE || f.inst->serial != serial) return AGES_ERR_STATE;
    if (!current_node_exists(ctx->world, *f.inst)) ages::dialog::flow_end(f, AGES_DIALOG_END_ASSET);
    else r = ages::dialog::flow_choose(f, choice_index);
    *out_count = f.cmds.count;
    return r;
}

ages_result AGES_CALL complete(ages_plugin_ctx* ctx, ages_dialog_instance h, uint32_t serial,
                               const ages_dialog_result* result, const ages_view* commands, uint32_t* out_count)
{
    if (!result) return AGES_ERR_INVALID_ARG;
    Flow f;
    ages_result r = open_flow(ctx, h, commands, out_count, &f);
    if (r != AGES_OK) return r;
    if (f.inst->status != AGES_DIALOG_STATUS_WAITING_HOST || f.inst->serial != serial) return AGES_ERR_STATE;
    r = ages::dialog::flow_complete(f, *result);
    *out_count = f.cmds.count;
    return r;
}

ages_result AGES_CALL refresh(ages_plugin_ctx* ctx, ages_dialog_instance h, const ages_view* commands,
                              uint32_t* out_count)
{
    Flow f;
    const ages_result r = open_flow(ctx, h, commands, out_count, &f);
    if (r != AGES_OK) return r;
    if (f.inst->status == AGES_DIALOG_STATUS_WAITING_CHOICE) ages::dialog::flow_refresh(f);
    *out_count = f.cmds.count;
    return AGES_OK;
}

ages_result AGES_CALL abort_dialog(ages_plugin_ctx* ctx, ages_dialog_instance h, const ages_view* commands,
                                   uint32_t* out_count)
{
    Flow f;
    const ages_result r = open_flow(ctx, h, commands, out_count, &f);
    if (r != AGES_OK) return r;
    if (waiting(*f.inst)) ages::dialog::flow_end(f, AGES_DIALOG_END_ABORTED);
    *out_count = f.cmds.count;
    return AGES_OK;
}

// ---- queries ---------------------------------------------------------------

ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_dialog_instance h, ages_dialog_instance_info* out)
{
    if (!ctx || !out || out->size != sizeof(*out) || out->version != AGES_DIALOG_INSTANCE_INFO_VERSION)
        return AGES_ERR_INVALID_ARG;
    const Instance* inst = get(ctx->world, h);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    out->asset_id = inst->asset_id;
    out->user = inst->user;
    out->node_asset_id = inst->current.node.asset_id;
    out->node_id = inst->current.node.node_id;
    out->status = inst->status;
    out->end_reason = inst->end_reason;
    out->serial = inst->serial;
    out->choice_count = ages::dialog::flow_choices(ctx->world, *inst, nullptr, 0);
    out->var_count = inst->var_count;
    out->scope_depth = inst->scope.count;
    out->checkpoint_count = inst->checkpoint_count;
    return AGES_OK;
}

ages_result AGES_CALL choices_read(ages_plugin_ctx* ctx, ages_dialog_instance h, ages_dialog_choice* out,
                                   uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Instance* inst = get(ctx->world, h);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    *out_count = ages::dialog::flow_choices(ctx->world, *inst, out, capacity);
    return *out_count > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL instance_list(ages_plugin_ctx* ctx, uint32_t first, uint32_t capacity,
                                    ages_dialog_instance* out, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const ages::HandlePool& pool = ctx->world.instances;
    const uint32_t total = pool.size();
    *out_count = total;
    for (uint32_t i = 0; i < capacity && first < total && i < total - first; ++i)
        out[i].id = pool.id_at(first + i);
    return AGES_OK;
}

const ages_dialog_api kApi = {
    sizeof(ages_dialog_api), AGES_DIALOG_API_MINOR,
    asset_register, asset_unregister, instance_create, instance_destroy, vars_write, vars_read,
    start, choose, complete, refresh, abort_dialog, instance_info, choices_read, instance_list,
};

// ---- plugin ----------------------------------------------------------------

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host)) return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->world.host = Host(host);
    ctx->world.assets.init(Host(host), AGES_MEM_ASSET);
    ctx->world.slots.init(Host(host), AGES_MEM_STATE);
    ctx->world.instances.init(Host(host), AGES_DIALOG_MAX_INSTANCES);
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    World& w = ctx->world;
    ages::dialog::clear_instances(w);
    for (uint32_t i = 0; i < w.assets.size(); ++i)
        w.host.free(w.assets[i].bytes);
    const Host host = w.host;
    host.destroy(ctx);
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return ages::dialog::world_state_save(ctx->world, out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    World& w = ctx->world;
    if (w.instances.size() != 0) return AGES_ERR_STATE;
    const ages_result r = ages::dialog::world_state_load(w, blob, size);
    if (r != AGES_OK) return r;
    // The assets registered now may declare other variables than the saved ones.
    for (uint32_t i = 0; i < w.slots.size(); ++i) {
        if (!w.slots[i]) continue;
        if (const Asset* a = ages::dialog::find_asset(w, w.slots[i]->asset_id)) remap_vars(*w.slots[i], a->view);
    }
    return AGES_OK;
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        { "max_instances", AGES_DIALOG_MAX_INSTANCES },
        { "max_choices", AGES_DIALOG_MAX_CHOICES },
        { "max_cmds", AGES_DIALOG_MAX_CMDS },
        { "max_scope_depth", AGES_DIALOG_MAX_SCOPE },
        { "max_checkpoints", AGES_DIALOG_MAX_CHECKPOINTS },
    };
    for (const auto& limit : kLimits) {
        if (strcmp(limit.key, key) == 0) {
            *out = limit.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "dialog", AGES_BUILD_ID, AGES_DIALOG_API_MAJOR, AGES_DIALOG_API_MINOR,
    AGES_DIALOG_STATE_SCHEMA, AGES_DIALOG_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(dialog) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
