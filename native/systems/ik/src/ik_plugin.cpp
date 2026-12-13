// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Library entry point: context, character handles, the RANGE solve, state save and load.
#include <string.h>

#include "src/ik_internal.hpp"

#ifdef AGES_TEST_STATE_SCHEMA
#define IK_STATE_SCHEMA AGES_TEST_STATE_SCHEMA
#else
#define IK_STATE_SCHEMA AGES_IK_STATE_SCHEMA
#endif

struct ages_plugin_ctx {
    ages::Host host;
    ages::anim::Space space;
    ages::HandlePool pool;
    ages::Array<ages::ik::Character*> characters;  // by slot index
};

namespace ages {
namespace ik {
namespace {

Character* character_of(const ages_plugin_ctx& ctx, uint64_t id)
{
    return ctx.pool.valid(id) ? ctx.characters[HandlePool::index(id)] : nullptr;
}

Character* make_character(ages_plugin_ctx& ctx, const ages_ikx_character_desc& desc, ages_result* result)
{
    Character* c = ctx.host.create<Character>();
    if (!c) { *result = AGES_ERR_OUT_OF_MEMORY; return nullptr; }
    c->parents.init(ctx.host, AGES_MEM_STATE);
    c->ref.init(ctx.host, AGES_MEM_STATE);
    *result = build_character(ctx.space, desc, c);
    if (*result != AGES_OK) { ctx.host.destroy(c); return nullptr; }
    return c;
}

void destroy_all(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.pool.size(); ++i) ctx.host.destroy(ctx.characters[ctx.pool.index_at(i)]);
    ctx.pool.clear();
    ctx.characters.clear();
}

ages_result AGES_CALL plugin_init(const ages_host_api* api, ages_plugin_ctx** out)
{
    if (!api || !out || !api->space) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    const Host host(api);
    const anim::Space space(*api->space);
    if (!space.valid()) return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = host;
    ctx->space = space;
    ctx->pool.init(host);
    ctx->characters.init(host, AGES_MEM_STATE);
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL plugin_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    destroy_all(*ctx);
    host.destroy(ctx);
}

// Characters carry their own definition (hosts register no assets for this library), so the
// state holds the descriptor, the skeleton and the smoothing history of each one.
ages_result AGES_CALL plugin_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, kSystemName, IK_STATE_SCHEMA);
    if (!w.begin_chunk(AGES_IK_CHUNK_CHARACTERS, 1, AGES_CHUNK_REQUIRED) || !ctx->pool.save(w)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        const Character& c = *ctx->characters[ctx->pool.index_at(i)];
        w.put(ctx->pool.id_at(i));
        w.put(c.desc);
        w.write(c.parents.data(), uint64_t(c.parents.size()) * sizeof(int32_t));
        w.write(c.ref.data(), uint64_t(c.ref.size()) * sizeof(ages_transform));
        w.put(c.params);
        w.put(c.state);
    }
    if (!w.end_chunk()) return AGES_ERR_OUT_OF_MEMORY;
    return w.finish(out);
}

ages_result load_chunks(ages_plugin_ctx& ctx, const void* blob, uint64_t size)
{
    BlobReader r;
    const ages_result opened = r.open(blob, size, kSystemName);
    if (opened < 0) return opened;
    if (r.schema() != IK_STATE_SCHEMA) return AGES_ERR_VERSION;
    bool seen = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == AGES_IK_CHUNK_CHARACTERS && chunk.version == 1 && !seen) {
            const ages_result pool_result = ctx.pool.load(r);
            if (pool_result < 0) return pool_result;
            if (!ctx.characters.resize(ctx.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t i = 0; i < ctx.characters.size(); ++i) ctx.characters[i] = nullptr;
            for (uint32_t i = 0; i < ctx.pool.size(); ++i) {
                uint64_t id = 0;
                ages_ikx_character_desc desc;
                if (r.get(&id) < 0 || id != ctx.pool.id_at(i) || r.get(&desc) < 0) return AGES_ERR_CORRUPT_DATA;
                if (desc.bone_count < 2 || desc.bone_count > AGES_IKX_MAX_BONES) return AGES_ERR_CORRUPT_DATA;
                Array<int32_t> parents(ctx.host, AGES_MEM_TEMP);
                Array<ages_transform> ref(ctx.host, AGES_MEM_TEMP);
                if (r.read_array(&parents, desc.bone_count) < 0 || r.read_array(&ref, desc.bone_count) < 0)
                    return AGES_ERR_CORRUPT_DATA;
                desc.parents = parents.data();
                desc.ref_pose = ref.data();
                ages_result made = AGES_OK;
                Character* c = make_character(ctx, desc, &made);
                if (!c) return made == AGES_ERR_OUT_OF_MEMORY ? made : AGES_ERR_CORRUPT_DATA;
                ctx.characters[HandlePool::index(id)] = c;
                if (r.get(&c->params) < 0 || r.get(&c->state) < 0) return AGES_ERR_CORRUPT_DATA;
            }
            seen = true;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result AGES_CALL plugin_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    destroy_all(*ctx);
    const ages_result result = load_chunks(*ctx, blob, size);
    if (result < 0) destroy_all(*ctx);
    return result;
}

ages_result AGES_CALL plugin_query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (strcmp(key, "characters") == 0) *out = ctx->pool.size();
    else if (strcmp(key, "max_bones") == 0) *out = AGES_IKX_MAX_BONES;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

// ---- the function table ---------------------------------------------------------------

ages_result AGES_CALL api_params_default(ages_plugin_ctx* ctx, ages_ikx_params* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    params_default(ctx->space, out);
    return AGES_OK;
}

ages_result AGES_CALL api_character_create(ages_plugin_ctx* ctx, const ages_ikx_character_desc* desc,
                                           ages_ikx_character* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!ctx || !desc) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    Character* c = make_character(*ctx, *desc, &result);
    if (!c) return result;
    const uint64_t id = ctx->pool.alloc();
    if (!id || (ctx->characters.size() < ctx->pool.slot_count() && !ctx->characters.resize(ctx->pool.slot_count()))) {
        if (id) ctx->pool.free(id);
        ctx->host.destroy(c);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->characters[HandlePool::index(id)] = c;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_character_destroy(ages_plugin_ctx* ctx, ages_ikx_character h)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Character* c = character_of(*ctx, h.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    ctx->characters[HandlePool::index(h.id)] = nullptr;
    ctx->pool.free(h.id);
    ctx->host.destroy(c);
    return AGES_OK;
}

ages_result AGES_CALL api_character_set_params(ages_plugin_ctx* ctx, ages_ikx_character h, const ages_ikx_params* params)
{
    if (!ctx || !params || params->size < sizeof(*params)) return AGES_ERR_INVALID_ARG;
    if (params->version != AGES_IKX_PARAMS_VERSION) return AGES_ERR_VERSION;
    Character* c = character_of(*ctx, h.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const float* f = &params->plant_height;
    for (int i = 0; i < 8; ++i)
        if (!anim::finitef(f[i])) return AGES_ERR_INVALID_ARG;
    if (!anim::finitef(params->fbik_pose_stiffness) || !anim::finitef(params->fbik_root_stiffness)) return AGES_ERR_INVALID_ARG;
    c->params = *params;
    return AGES_OK;
}

ages_result AGES_CALL api_character_reset(ages_plugin_ctx* ctx, ages_ikx_character h)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Character* c = character_of(*ctx, h.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    c->state = SolveState();
    return AGES_OK;
}

ages_result AGES_CALL api_limb_lengths(ages_plugin_ctx* ctx, ages_ikx_character h, uint32_t limb, float* upper, float* lower)
{
    if (!ctx || !upper || !lower) return AGES_ERR_INVALID_ARG;
    const Character* c = character_of(*ctx, h.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    if (limb >= c->desc.limb_count) return AGES_ERR_INVALID_ARG;
    *upper = c->upper[limb];
    *lower = c->lower[limb];
    return AGES_OK;
}

void AGES_CALL api_solve_range(ages_plugin_ctx* ctx, const ages_ikx_frame* frame, uint32_t begin, uint32_t end,
                               uint32_t worker_index)
{
    (void)worker_index;
    if (!ctx || !frame || frame->size < sizeof(*frame) || frame->version != AGES_IKX_FRAME_VERSION) return;
    if (!frame->characters || !frame->poses || !frame->pose_offsets) return;
    if (end > frame->count) end = uint32_t(frame->count);
    for (uint32_t i = begin; i < end; ++i) {
        Character* c = character_of(*ctx, frame->characters[i].id);
        if (!c) continue;
        const bool has_goals = frame->goals && frame->goal_offsets && frame->goal_counts;
        const uint32_t goal_count = has_goals ? frame->goal_counts[i] : 0;
        const ages_ikx_goal* goals = has_goals ? frame->goals + frame->goal_offsets[i] : nullptr;
        ages_ikx_result* results = (has_goals && frame->results) ? frame->results + frame->goal_offsets[i] : nullptr;
        solve_character(ctx->space, *c, frame->poses + frame->pose_offsets[i], goals, goal_count, results,
                        frame->delta_time);
    }
}

const ages_ik_api kApi = {
    sizeof(ages_ik_api),
    AGES_IK_API_MINOR,
    api_params_default,
    api_character_create,
    api_character_destroy,
    api_character_set_params,
    api_character_reset,
    api_limb_lengths,
    api_solve_range,
};

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    AGES_IK_SYSTEM_NAME,
    "ik 1.0",
    AGES_IK_API_MAJOR,
    AGES_IK_API_MINOR,
    IK_STATE_SCHEMA,
    AGES_IK_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    plugin_init,
    plugin_shutdown,
    plugin_state_save,
    plugin_state_load,
    plugin_query,
    &kApi,
};

}  // namespace
}  // namespace ik
}  // namespace ages

AGES_PLUGIN_ENTRY(ik)
{
    return host_abi_major == AGES_ABI_MAJOR ? &ages::ik::kDesc : nullptr;
}
