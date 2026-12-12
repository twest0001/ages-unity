// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// IK instances: create, per-instance solver overrides, the RANGE solve and the RIKI chunk.
#include <string.h>

#include "src/context.hpp"
#include "src/settings.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {

namespace {

IkInstance* instance_of(const ages_plugin_ctx& ctx, uint64_t id)
{
    return ctx.ik_pool.valid(id) ? ctx.ik[HandlePool::index(id)] : nullptr;
}

uint64_t solve_bytes(uint32_t bones, uint32_t goals)
{
    return uint64_t(bones) * (2 * sizeof(Transform) + 1) +
           uint64_t(goals) * (sizeof(rig::GoalInput) + sizeof(rig::GoalState)) + 256;
}

void destroy_instance(ages_plugin_ctx& ctx, IkInstance* instance)
{
    if (!instance) return;
    ctx.registry.release(instance->rig_id);
    ctx.host.destroy(instance);
}

// MAIN. Builds an instance for a registered rig and takes a reference on it.
ages_result make_instance(ages_plugin_ctx& ctx, ages_asset_id rig_id, uint64_t user_data, IkInstance** out)
{
    const RigRuntime* rig = find_rig(ctx, rig_id);
    if (!rig) return AGES_ERR_NOT_FOUND;
    if (!ctx.scratch.reserve_bytes(solve_bytes(rig->asset.def.skeleton.bone_count, rig->asset.def.goal_count)))
        return AGES_ERR_OUT_OF_MEMORY;
    IkInstance* instance = ctx.host.create<IkInstance>();
    if (!instance) return AGES_ERR_OUT_OF_MEMORY;
    instance->rig_id = rig_id;
    instance->rig = rig;
    instance->user_data = user_data;
    for (auto& o : instance->overrides) o.init(ctx.host, AGES_MEM_STATE);
    if (!instance->processor.init(ctx.host, ctx.space, rig->asset.def)) {
        ctx.host.destroy(instance);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx.registry.add_ref(rig_id);
    *out = instance;
    return AGES_OK;
}

// Decodes a solver record and applies it to the instance.
bool apply_override(IkInstance& instance, uint32_t index, const uint64_t* record, uint32_t words)
{
    const SolverLimits limits = {instance.rig->asset.def.skeleton.bone_count, instance.rig->asset.def.goal_count};
    rig::SolverDef def;
    rig::Solver::Settings settings;
    if (!solver_decode(reinterpret_cast<const uint8_t*>(record), uint64_t(words) * 8, limits, &def, &settings))
        return false;
    return instance.processor.set_solver(index, def.kind, def.enabled, def.settings);
}

bool usable(const ages_transform& t)
{
    return finite_vec(t.pos) && finite_vec(t.scale) && finite_quat(t.rot);
}

// Validates and converts one instance's goals; later entries for a goal win.
void gather_goals(const ages_ik_frame& frame, uint32_t item, uint32_t goal_count, rig::GoalInput* out)
{
    for (uint32_t g = 0; g < goal_count; ++g) out[g].active = false;
    if (!frame.goals || !frame.goal_offsets || !frame.goal_counts) return;
    const ages_ik_goal* goals = frame.goals + frame.goal_offsets[item];
    for (uint32_t i = 0; i < frame.goal_counts[item]; ++i) {
        const ages_ik_goal& g = goals[i];
        if (g.goal >= goal_count) continue;
        rig::GoalInput& in = out[g.goal];
        in.active = false;
        if (!g.enabled || !finite_vec(g.position) || !finite_quat(g.rotation) || !anim::finitef(g.position_alpha) ||
            !anim::finitef(g.rotation_alpha))
            continue;
        if (g.position_space < AGES_IK_SPACE_ADDITIVE || g.position_space > AGES_IK_SPACE_WORLD ||
            g.rotation_space < AGES_IK_SPACE_ADDITIVE || g.rotation_space > AGES_IK_SPACE_WORLD)
            continue;
        in.active = true;
        in.position_space = g.position_space;
        in.rotation_space = g.rotation_space;
        in.position_alpha = anim::saturate(g.position_alpha);
        in.rotation_alpha = anim::saturate(g.rotation_alpha);
        in.position = g.position;
        in.rotation = anim::quat_normalize(g.rotation);
    }
}

void solve_item(const ages_ik_frame& frame, uint32_t item, IkInstance& instance, anim::ScratchArena arena)
{
    const rig::RigDef& def = instance.rig->asset.def;
    const uint32_t bones = def.skeleton.bone_count;
    const int32_t* parents = def.skeleton.parents;
    rig::Pose pose;
    pose.global = arena.alloc<Transform>(bones);
    pose.local = arena.alloc<Transform>(bones);
    pose.mark = arena.alloc<uint8_t>(bones);
    rig::GoalInput* inputs = arena.alloc<rig::GoalInput>(def.goal_count);
    rig::GoalState* states = arena.alloc<rig::GoalState>(def.goal_count);
    if (!pose.global || !pose.local || !pose.mark || !inputs || !states) return;

    ages_transform* io = frame.poses + frame.pose_offsets[item];
    const bool local = (frame.flags & AGES_IK_FRAME_POSE_LOCAL) != 0;
    for (uint32_t b = 0; b < bones; ++b) {
        if (!usable(io[b])) return;  // leave a broken pose as it is
        pose.global[b] = Transform::from(io[b]);
        if (local && parents[b] >= 0) pose.global[b] = pose.global[b] * pose.global[parents[b]];
    }

    Transform world;
    if (frame.world_from_model && usable(frame.world_from_model[item]))
        world = Transform::from(frame.world_from_model[item]);
    // Without world_from_model, world-space goals are read as MODEL.
    gather_goals(frame, item, def.goal_count, inputs);
    instance.processor.solve(&pose, inputs, states, world);

    for (uint32_t b = 0; b < bones; ++b) {
        const Transform& t = local && parents[b] >= 0 ? pose.global[b].relative_to(pose.global[parents[b]])
                                                      : pose.global[b];
        io[b] = t.to_ages();
    }
}

}  // namespace

void destroy_all_ik(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.ik_pool.size(); ++i) destroy_instance(ctx, ctx.ik[ctx.ik_pool.index_at(i)]);
    ctx.ik_pool.clear();
    ctx.ik.clear();
}

bool save_ik_chunk(const ages_plugin_ctx& ctx, BlobWriter& w)
{
    if (!w.begin_chunk(AGES_RETARGET_CHUNK_IK_INSTANCES, 1, AGES_CHUNK_REQUIRED) || !ctx.ik_pool.save(w))
        return false;
    for (uint32_t i = 0; i < ctx.ik_pool.size(); ++i) {
        const IkInstance& instance = *ctx.ik[ctx.ik_pool.index_at(i)];
        w.put(ctx.ik_pool.id_at(i));
        w.put(instance.rig_id);
        w.put(instance.user_data);
        const uint32_t solvers = instance.processor.solver_count();
        w.put(solvers);
        for (uint32_t s = 0; s < solvers; ++s) {
            const Array<uint64_t>& record = instance.overrides[s];
            w.put(record.size());
            w.write(record.data(), uint64_t(record.size()) * 8);
            // Hinge hysteresis of the limb solver carries over between frames.
            const Array<rig::LimbLink>& links = instance.processor.solver(s).links;
            w.put(links.size());
            for (uint32_t l = 0; l < links.size(); ++l) {
                w.put(links[l].real_bend_dir);
                w.put(links[l].base_bend_dir);
            }
        }
    }
    return w.end_chunk();
}

ages_result load_ik_chunk(ages_plugin_ctx& ctx, BlobReader& r)
{
    const ages_result pool_result = ctx.ik_pool.load(r);
    if (pool_result < 0) return pool_result;
    if (!ctx.ik.resize(ctx.ik_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx.ik.size(); ++i) ctx.ik[i] = nullptr;
    for (uint32_t i = 0; i < ctx.ik_pool.size(); ++i) {
        uint64_t id = 0, rig_id = 0, user_data = 0;
        uint32_t solvers = 0;
        if (r.get(&id) < 0 || r.get(&rig_id) < 0 || r.get(&user_data) < 0 || r.get(&solvers) < 0 ||
            id != ctx.ik_pool.id_at(i))
            return AGES_ERR_CORRUPT_DATA;
        IkInstance* instance = nullptr;
        const ages_result made = make_instance(ctx, rig_id, user_data, &instance);
        if (made < 0) return made;
        ctx.ik[ctx.ik_pool.index_at(i)] = instance;
        if (solvers != instance->processor.solver_count()) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t s = 0; s < solvers; ++s) {
            uint32_t words = 0;
            if (r.get(&words) < 0) return AGES_ERR_CORRUPT_DATA;
            const ages_result read = r.read_array(&instance->overrides[s], words);
            if (read < 0) return read;
            if (words && !apply_override(*instance, s, instance->overrides[s].data(), words))
                return AGES_ERR_CORRUPT_DATA;
            Array<rig::LimbLink>& links = instance->processor.solver(s).links;
            uint32_t count = 0;
            if (r.get(&count) < 0 || count != links.size()) return AGES_ERR_CORRUPT_DATA;
            for (uint32_t l = 0; l < count; ++l)
                if (r.get(&links[l].real_bend_dir) < 0 || r.get(&links[l].base_bend_dir) < 0)
                    return AGES_ERR_CORRUPT_DATA;
        }
    }
    return AGES_OK;
}

extern "C" {

ages_result AGES_CALL api_ik_create(ages_plugin_ctx* ctx, const ages_ik_instance_desc* desc, ages_ik_instance* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!ctx || !desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_IK_INSTANCE_DESC_VERSION) return AGES_ERR_VERSION;
    IkInstance* instance = nullptr;
    const ages_result result = make_instance(*ctx, desc->rig, desc->user_data, &instance);
    if (result < 0) return result;
    const uint64_t id = ctx->ik_pool.alloc();
    if (!id || (ctx->ik.size() < ctx->ik_pool.slot_count() && !ctx->ik.resize(ctx->ik_pool.slot_count()))) {
        if (id) ctx->ik_pool.free(id);
        destroy_instance(*ctx, instance);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->ik[HandlePool::index(id)] = instance;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_ik_destroy(ages_plugin_ctx* ctx, ages_ik_instance inst)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    IkInstance* instance = instance_of(*ctx, inst.id);
    if (!instance) return AGES_ERR_INVALID_HANDLE;
    ctx->ik[HandlePool::index(inst.id)] = nullptr;
    ctx->ik_pool.free(inst.id);
    destroy_instance(*ctx, instance);
    return AGES_OK;
}

ages_result AGES_CALL api_ik_set_solver(ages_plugin_ctx* ctx, ages_ik_instance inst, uint32_t solver_index,
                                        const ages_rig_solver_desc* solver)
{
    if (!ctx || !solver) return AGES_ERR_INVALID_ARG;
    IkInstance* instance = instance_of(*ctx, inst.id);
    if (!instance) return AGES_ERR_INVALID_HANDLE;
    if (solver_index >= instance->processor.solver_count() ||
        solver->kind != instance->processor.solver(solver_index).kind)
        return AGES_ERR_INVALID_ARG;
    const SolverLimits limits = {instance->rig->asset.def.skeleton.bone_count, instance->rig->asset.def.goal_count};
    Array<uint64_t> record(ctx->host, AGES_MEM_TEMP);
    DefaultSettings defaults;
    ages_rig_solver_desc resolved = *solver;
    resolved.settings = settings_or_default(ctx->space, false, resolved.kind, resolved.settings, &defaults);
    if (!solver_encode(resolved, limits, record)) return AGES_ERR_INVALID_ARG;
    Array<uint64_t>& stored = instance->overrides[solver_index];
    if (!stored.resize(record.size())) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(stored.data(), record.data(), size_t(record.size()) * 8);
    return apply_override(*instance, solver_index, stored.data(), stored.size()) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL api_ik_solve_range(ages_plugin_ctx* ctx, const ages_ik_frame* frame, uint32_t begin, uint32_t end,
                                  uint32_t worker_index)
{
    if (!ctx || !frame || frame->size < sizeof(*frame) || frame->version != AGES_IK_FRAME_VERSION) return;
    if (!frame->instances || !frame->poses || !frame->pose_offsets || worker_index >= ctx->scratch.workers()) return;
    if (end > frame->instance_count) end = uint32_t(frame->instance_count);
    for (uint32_t i = begin; i < end; ++i) {
        IkInstance* instance = instance_of(*ctx, frame->instances[i].id);
        if (instance) solve_item(*frame, i, *instance, ctx->scratch.for_worker(worker_index));
    }
}

}  // extern "C"

}  // namespace retarget
}  // namespace ages
