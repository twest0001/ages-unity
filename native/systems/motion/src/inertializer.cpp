// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/inertializer.hpp"

#include <string.h>

#include "src/mathx.hpp"
#include "src/settings.hpp"

namespace ages {
namespace motion {

namespace {

// Everything an instance is made from; also the saved form (4-byte fields only).
struct Settings {
    uint32_t bone_count, curve_count, method;
    int32_t default_ease;
    float default_duration, half_life, half_life_min, half_life_max;
    float max_translation_velocity, max_rotation_velocity, max_scale_velocity, max_curve_velocity;
    float blend_time_multiplier;
    uint32_t linear_scales;
};

inline uint64_t aligned(uint64_t n) { return (n + 15u) & ~uint64_t(15); }
inline float positive_or(float value, float fallback)
{
    return value > 0.0f && mathx::finitef(value) ? value : fallback;
}

bool settings_valid(const Settings& s)
{
    const float* f = &s.default_duration;
    for (int i = 0; i < 9; ++i)
        if (!(f[i] >= 0.0f) || !mathx::finitef(f[i])) return false;
    return s.bone_count >= 1 && s.bone_count <= AGES_ANIM_MAX_BONES && s.curve_count <= AGES_ANIM_MAX_CURVES &&
           s.method <= inertial::kMethodDeadBlend && s.default_ease >= AGES_EASE_LINEAR &&
           s.default_ease <= AGES_EASE_EXP_IN_OUT && s.half_life_min <= s.half_life_max && s.linear_scales <= 1;
}

Settings settings_of(const Inertializer& in)
{
    const inertial::Config& c = in.config;
    return Settings{c.bone_count,          c.curve_count,   c.method,
                    c.default_ease,        c.default_duration, c.half_life,
                    c.half_life_min,       c.half_life_max, c.max_translation_velocity,
                    c.max_rotation_velocity, c.max_scale_velocity, c.max_curve_velocity,
                    c.blend_time_multiplier, c.linear_scales};
}

// Allocates the instance memory and fills the derived fields. The per-bone and
// curve arrays are left zeroed (filtered, curve ids) or 1 (bone_scale).
ages_result build(ages_plugin_ctx& ctx, Inertializer& in, ages_asset_id skeleton, const Settings& s)
{
    anim::SkeletonView view;
    if (!ctx.registry.skeleton(skeleton, &view)) return AGES_ERR_NOT_FOUND;
    if (view.bone_count != s.bone_count) return AGES_ERR_CORRUPT_DATA;

    inertial::Config& c = in.config;
    c.bone_count = s.bone_count;
    c.curve_count = s.curve_count;
    c.method = s.method;
    c.default_ease = s.default_ease;
    c.default_duration = s.default_duration;
    c.half_life = s.half_life;
    c.half_life_min = s.half_life_min;
    c.half_life_max = s.half_life_max;
    c.max_translation_velocity = s.max_translation_velocity;
    c.max_rotation_velocity = s.max_rotation_velocity;
    c.max_scale_velocity = s.max_scale_velocity;
    c.max_curve_velocity = s.max_curve_velocity;
    c.blend_time_multiplier = s.blend_time_multiplier;
    c.linear_scales = s.linear_scales;
    c.translation_epsilon = ctx.space.cm(1.0e-4f);

    const uint64_t scale_bytes = aligned(uint64_t(s.bone_count) * sizeof(float));
    const uint64_t curve_bytes = aligned(uint64_t(s.curve_count) * sizeof(uint32_t));
    const uint64_t flag_bytes = aligned(s.bone_count);
    in.block_size = inertial::bind(c, nullptr, nullptr);
    const uint64_t total = scale_bytes + curve_bytes + 2 * flag_bytes + in.block_size;
    in.memory = static_cast<uint8_t*>(ctx.host.alloc_bytes(total, 16, AGES_MEM_STATE));
    if (!in.memory) return AGES_ERR_OUT_OF_MEMORY;
    memset(in.memory, 0, size_t(total));
    in.bone_scale = reinterpret_cast<float*>(in.memory);
    in.curve_name_ids = reinterpret_cast<uint32_t*>(in.memory + scale_bytes);
    in.filtered = in.memory + scale_bytes + curve_bytes;
    in.is_root = in.filtered + flag_bytes;
    in.block = in.is_root + flag_bytes;
    for (uint32_t i = 0; i < s.bone_count; ++i) {
        in.bone_scale[i] = 1.0f;
        in.is_root[i] = view.parents[i] < 0 ? 1 : 0;
    }
    c.bone_scale = in.bone_scale;
    c.filtered = in.filtered;
    c.is_root = in.is_root;
    inertial::bind(c, in.block, &in.buffers);
    in.skeleton = skeleton;
    in.holds_skeleton = ctx.registry.add_ref(skeleton);
    return AGES_OK;
}

bool state_valid(const inertial::State& s)
{
    return s.active <= 1 && s.pending <= 1 && s.pending_space >= 0 && s.pending_space <= 2 && s.pending_ease >= 0 &&
           s.pending_ease <= AGES_EASE_EXP_IN_OUT && s.ease >= 0 && s.ease <= AGES_EASE_EXP_IN_OUT &&
           s.history <= 2 && s.newest <= 1;
}

}  // namespace

void Inertializer::release(ages_plugin_ctx& ctx)
{
    if (memory) ctx.host.free(memory);
    memory = nullptr;
    if (holds_skeleton) ctx.registry.release(skeleton);
    holds_skeleton = false;
}

ages_result inertializer_make(ages_plugin_ctx& context, const ages_inertializer_desc* desc, Inertializer** out)
{
    ages_plugin_ctx* ctx = &context;
    *out = nullptr;
    if (desc->size < sizeof(ages_inertializer_desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_INERTIALIZER_DESC_VERSION) return AGES_ERR_VERSION;
    anim::SkeletonView view;
    if (!ctx->registry.skeleton(desc->skeleton, &view)) return AGES_ERR_NOT_FOUND;
    ages_inertializer_settings cfg;
    const ages_result read = read_settings(ctx->space, desc->settings, AGES_INERTIALIZER_SETTINGS_VERSION, &cfg);
    if (read != AGES_OK) return read;
    if (cfg.method < 0 || cfg.method > AGES_INERTIAL_METHOD_DEAD_BLEND || cfg.default_ease < AGES_EASE_LINEAR ||
        cfg.default_ease > AGES_EASE_EXP_IN_OUT || desc->curve_count > AGES_ANIM_MAX_CURVES ||
        (desc->curve_count && !desc->curve_name_ids) || desc->filtered_bone_count > view.bone_count ||
        (desc->filtered_bone_count && !desc->filtered_bones))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < desc->filtered_bone_count; ++i)
        if (desc->filtered_bones[i] < 0 || uint32_t(desc->filtered_bones[i]) >= view.bone_count)
            return AGES_ERR_INVALID_ARG;
    if (desc->bone_duration_scale)
        for (uint32_t i = 0; i < view.bone_count; ++i)
            if (!(desc->bone_duration_scale[i] >= 0.0f) || !mathx::finitef(desc->bone_duration_scale[i]))
                return AGES_ERR_INVALID_ARG;

    // A zero field means the 5.9 default.
    Settings s = {};
    s.bone_count = view.bone_count;
    s.curve_count = desc->curve_count;
    s.method = uint32_t(cfg.method);
    s.default_ease = cfg.default_ease;
    s.default_duration = positive_or(cfg.default_duration, 0.25f);
    s.half_life = positive_or(cfg.extrapolation_half_life, 1.0f);
    s.half_life_min = positive_or(cfg.extrapolation_half_life_min, 0.05f);
    s.half_life_max = positive_or(cfg.extrapolation_half_life_max, 1.0f);
    if (s.half_life_max < s.half_life_min) s.half_life_max = s.half_life_min;
    s.max_translation_velocity = positive_or(cfg.max_translation_velocity, ctx->space.cm(500.0f));
    s.max_rotation_velocity = positive_or(cfg.max_rotation_velocity, anim::Space::deg(360.0f));
    s.max_scale_velocity = positive_or(cfg.max_scale_velocity, 4.0f);
    s.max_curve_velocity = positive_or(cfg.max_curve_velocity, 100.0f);
    s.blend_time_multiplier = positive_or(cfg.blend_time_multiplier, 1.0f);
    s.linear_scales = cfg.linear_scales ? 1u : 0u;

    Inertializer* in = ctx->host.create<Inertializer>();
    if (!in) return AGES_ERR_OUT_OF_MEMORY;
    in->user_data = desc->user_data;
    ages_result result = build(*ctx, *in, desc->skeleton, s);
    if (result >= 0) {
        if (desc->bone_duration_scale)
            memcpy(in->bone_scale, desc->bone_duration_scale, size_t(s.bone_count) * sizeof(float));
        for (uint32_t i = 0; i < desc->filtered_bone_count; ++i) in->filtered[desc->filtered_bones[i]] = 1;
        if (s.curve_count)
            memcpy(in->curve_name_ids, desc->curve_name_ids, size_t(s.curve_count) * sizeof(uint32_t));
        *out = in;
    }
    if (result < 0) {
        in->release(*ctx);
        ctx->host.destroy(in);
    }
    return result;
}

ages_result AGES_CALL inertializer_create(ages_plugin_ctx* ctx, const ages_inertializer_desc* desc,
                                          ages_inertializer* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Inertializer* in = nullptr;
    const ages_result result = inertializer_make(*ctx, desc, &in);
    if (result < 0) return result;
    out->id = ctx->inertializers.add(in);
    if (!out->id) {
        in->release(*ctx);
        ctx->host.destroy(in);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return result;
}

ages_result AGES_CALL inertializer_destroy(ages_plugin_ctx* ctx, ages_inertializer inst)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return ctx->inertializers.remove(*ctx, ctx->host, inst.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL inertialize_request(ages_plugin_ctx* ctx, const ages_inertialize_request* reqs, uint32_t count)
{
    if (!ctx || (count && !reqs)) return AGES_ERR_INVALID_ARG;
    for (uint32_t r = 0; r < count; ++r) {  // all or nothing
        const ages_inertialize_request& q = reqs[r];
        const Inertializer* in = ctx->inertializers.find(q.inst.id);
        if (!in) return AGES_ERR_INVALID_HANDLE;
        if (q.space < AGES_INERTIAL_SPACE_DEFAULT || q.space > AGES_INERTIAL_SPACE_WORLD_ROTATION || q.ease < -1 ||
            q.ease > AGES_EASE_EXP_IN_OUT || !mathx::finitef(q.duration))
            return AGES_ERR_INVALID_ARG;
        if (q.bone_duration_scale)
            for (uint32_t i = 0; i < in->config.bone_count; ++i)
                if (!(q.bone_duration_scale[i] >= 0.0f) || !mathx::finitef(q.bone_duration_scale[i]))
                    return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t r = 0; r < count; ++r) {
        const ages_inertialize_request& q = reqs[r];
        Inertializer* in = ctx->inertializers.find(q.inst.id);
        inertial::request(in->config, in->state, in->buffers, q.duration, q.space, q.ease, q.bone_duration_scale);
    }
    return AGES_OK;
}

void AGES_CALL inertialize_range(ages_plugin_ctx* ctx, const ages_inertialize_frame* frame, uint32_t begin,
                                 uint32_t end, uint32_t)
{
    if (!ctx || !frame || frame->size < sizeof(ages_inertialize_frame) ||
        frame->version != AGES_INERTIALIZE_FRAME_VERSION || !frame->instances || !frame->poses ||
        !frame->pose_offsets)
        return;
    if (end > frame->instance_count) end = uint32_t(frame->instance_count);
    const bool reset = (frame->flags & AGES_INERTIAL_FRAME_RESET) != 0;
    const ages_transform identity = mathx::transform_identity();
    for (uint32_t i = begin; i < end; ++i) {
        Inertializer* in = ctx->inertializers.find(frame->instances[i].id);
        if (!in) {
            if (frame->blending) frame->blending[i] = 0;
            continue;
        }
        inertial::Config config = in->config;
        float* curves = nullptr;
        if (frame->curves && frame->curve_offsets)
            curves = frame->curves + frame->curve_offsets[i];
        else
            config.curve_count = 0;  // no curve arrays this frame
        const bool blending = inertial::evaluate(config, in->state, in->buffers, frame->dt, reset,
                                                 frame->poses + frame->pose_offsets[i], curves,
                                                 frame->world_from_model ? frame->world_from_model[i] : identity);
        if (frame->blending) frame->blending[i] = blending ? 1u : 0u;
    }
}

void inertializer_write(const Inertializer& in, BlobWriter& w)
{
    const Settings s = settings_of(in);
    w.put(in.skeleton);
    w.put(in.user_data);
    w.put(s);
    w.put(in.state);
    w.write(in.bone_scale, uint64_t(s.bone_count) * sizeof(float));
    w.write(in.curve_name_ids, uint64_t(s.curve_count) * sizeof(uint32_t));
    w.write(in.filtered, s.bone_count);
    w.write(in.block, in.block_size);
}

ages_result inertializer_read(ages_plugin_ctx& ctx, BlobReader& r, Inertializer** out)
{
    ages_asset_id skeleton = 0;
    uint64_t user_data = 0;
    Settings s = {};
    inertial::State state = {};
    if (r.get(&skeleton) < 0 || r.get(&user_data) < 0 || r.get(&s) < 0 || r.get(&state) < 0 || !settings_valid(s) ||
        !state_valid(state))
        return AGES_ERR_CORRUPT_DATA;
    Inertializer* in = ctx.host.create<Inertializer>();
    if (!in) return AGES_ERR_OUT_OF_MEMORY;
    *out = in;  // the caller frees it, also after a failure
    in->user_data = user_data;
    const ages_result result = build(ctx, *in, skeleton, s);
    if (result < 0) return result;
    in->state = state;
    if (r.read(in->bone_scale, uint64_t(s.bone_count) * sizeof(float)) < 0 ||
        r.read(in->curve_name_ids, uint64_t(s.curve_count) * sizeof(uint32_t)) < 0 ||
        r.read(in->filtered, s.bone_count) < 0 || r.read(in->block, in->block_size) < 0)
        return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

bool inertializers_save(const ages_plugin_ctx& ctx, BlobWriter& w)
{
    const InstanceTable<Inertializer>& table = ctx.inertializers;
    if (!table.pool.save(w)) return false;
    for (uint32_t i = 0; i < table.pool.size(); ++i) {
        inertializer_write(*table.items[table.pool.index_at(i)], w);
    }
    return w.ok();
}

ages_result inertializers_load(ages_plugin_ctx& ctx, BlobReader& r)
{
    InstanceTable<Inertializer>& table = ctx.inertializers;
    ages_result result = table.pool.load(r);
    if (result < 0) return result;
    if (!table.items.resize(table.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < table.pool.size(); ++i) {
        // In the table at once, so that a failure below is cleaned up by clear().
        result = inertializer_read(ctx, r, &table.items[table.pool.index_at(i)]);
        if (result < 0) return result;
    }
    return AGES_OK;
}

}  // namespace motion
}  // namespace ages
