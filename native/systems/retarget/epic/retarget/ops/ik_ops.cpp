// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/RunIKRigOp.cpp, Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/IKChainsOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: no containers; per-axis weights and heights go through the host's
// axes; chain settings absent from an op use the defaults; the limb solver's
// hinge history is saved with the op.

#include "epic/retarget/ops/ops.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

// A source chain driving one goal of the IK rig.
struct GoalChain {
    int32_t source_chain;
    int32_t target_chain;  // in the IK rig's chains
    int32_t goal;
    float inverse_source_length;
    float target_length;
};

// Fails (returns false) if a chain cannot drive its goal.
bool resolve_goal_chain(const Context& c, const IkTarget& ik, int32_t rig_chain, GoalChain* out)
{
    const int32_t goal = ik.rig->chains[rig_chain].goal;
    const int32_t target = ik.target_chain[rig_chain];
    if (goal < 0 || target < 0) return false;
    const int32_t source = c.def->chain_map[target];
    if (source < 0) return false;
    const ResolvedChain& sc = c.source.chains.chains[source];
    const ResolvedChain& tc = ik.chains->chains[rig_chain];
    if (sc.count < 2) return false;
    const float source_length = dmath::distance(c.source.chains.ref_global[sc.first].t,
                                                c.source.chains.ref_global[sc.first + sc.count - 1].t);
    const float target_length =
        dmath::distance(ik.chains->ref_global[tc.first].t, ik.chains->ref_global[tc.first + tc.count - 1].t);
    const float shortest = c.space.cm(1.0e-4f);
    if (source_length <= shortest || target_length <= shortest) return false;
    *out = {source, rig_chain, goal, 1.0f / source_length, target_length};
    return true;
}

// Where the target limb's end goes: the source limb's direction and normalized
// length, from the target limb's current start.
ages_vec3 limb_end(const Context& c, const IkTarget& ik, const GoalChain& g, ages_vec3* start_out)
{
    const ResolvedChain& sc = c.source.chains.chains[g.source_chain];
    const ResolvedChain& tc = ik.chains->chains[g.target_chain];
    const ages_vec3 source_start = c.source_pose[c.source.chains.bones[sc.first]].t;
    const ages_vec3 source_end = c.source_pose[c.source.chains.bones[sc.first + sc.count - 1]].t;
    const ages_vec3 vector = source_end - source_start;
    // The pelvis movement the legs should not follow.
    const ages_vec3 delta = c.pelvis.translation_delta;
    const ages_vec3 follow = scale_horizontal_vertical(c.space, delta, c.pelvis.affect_ik_horizontal,
                                                       c.pelvis.affect_ik_vertical);
    const ages_vec3 start = c.out[ik.chains->bones[tc.first]].t - (delta - follow);
    if (start_out) *start_out = start;
    return start + vector * g.inverse_source_length * g.target_length;
}

// The source end bone's rotation change applied to the target end bone's rest rotation.
ages_quat limb_rotation(const Context& c, const IkTarget& ik, const GoalChain& g, ages_quat* source_current)
{
    const ResolvedChain& sc = c.source.chains.chains[g.source_chain];
    const ResolvedChain& tc = ik.chains->chains[g.target_chain];
    const uint32_t source_last = sc.first + sc.count - 1;
    const ages_quat current = c.source_pose[c.source.chains.bones[source_last]].q;
    const ages_quat delta =
        anim::quat_normalize(current * anim::quat_inverse(c.source.chains.ref_global[source_last].q));
    if (source_current) *source_current = current;
    return delta * ik.chains->ref_global[tc.first + tc.count - 1].q;
}

/* ---- Run IK ------------------------------------------------------------------ */
struct RunChain {
    GoalChain chain;
    ages_rt_run_ik_chain settings;
};

struct RunData {
    Host host;
    rig::Processor processor;
    ChainSet chains;
    Array<int32_t> target_chain;
    Array<Goal> goals;
    Array<RunChain> run_chains;
    Array<Transform> local;
    Array<uint8_t> mark;
    Array<rig::GoalInput> inputs;
    Array<rig::GoalState> states;
    IkTarget target;
};

bool run_create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    RunData* d = host.create<RunData>();
    if (!d) return false;
    *data = d;
    d->host = host;
    d->target_chain.init(host, AGES_MEM_STATE);
    d->goals.init(host, AGES_MEM_STATE);
    d->run_chains.init(host, AGES_MEM_STATE);
    d->local.init(host, AGES_MEM_STATE);
    d->mark.init(host, AGES_MEM_STATE);
    d->inputs.init(host, AGES_MEM_STATE);
    d->states.init(host, AGES_MEM_STATE);

    const rig::RigDef* rig = def.ik_rig;
    if (!rig || !d->processor.init(host, c.space, *rig)) return false;
    const uint32_t bones = c.target.bone_count();
    if (!d->chains.build(host, *rig, c.target.ref_global.data(), c.target.ref_local.data()) ||
        !d->target_chain.resize(rig->chain_count) || !d->goals.resize(rig->goal_count) ||
        !d->inputs.resize(rig->goal_count) || !d->states.resize(rig->goal_count) || !d->local.resize(bones) ||
        !d->mark.resize(bones))
        return false;

    const rig::RigDef& target = *c.target.rig;
    for (uint32_t i = 0; i < rig->chain_count; ++i) {
        d->target_chain[i] = -1;
        for (uint32_t t = 0; t < target.chain_count; ++t)
            if (target.chains[t].name_id == rig->chains[i].name_id) d->target_chain[i] = int32_t(t);
    }
    d->target = {rig, &d->chains, d->target_chain.data(), d->goals.data()};

    const auto* items = static_cast<const ages_rt_run_ik_chain*>(def.items);
    for (uint32_t i = 0; i < rig->chain_count; ++i) {
        RunChain run = {};
        if (!resolve_goal_chain(c, d->target, int32_t(i), &run.chain)) continue;
        run.settings.enabled = 1;
        run.settings.chain_position_alpha = 1.0f;
        run.settings.chain_rotation_alpha = 1.0f;
        run.settings.final_position_alpha = 1.0f;
        run.settings.final_rotation_alpha = 1.0f;
        for (uint32_t k = 0; k < def.item_count; ++k)
            if (def.item_chains[k] == d->target_chain[i]) run.settings = items[k];
        if (!d->run_chains.push(run)) return false;
    }
    return true;
}

void run_destroy(Host host, void* data) { host.destroy(static_cast<RunData*>(data)); }

const IkTarget* run_ik_target(const void* data) { return &static_cast<const RunData*>(data)->target; }

// Goals start on the target's current pose, then move toward the source limbs.
void run_before_children(Context& c, void* data)
{
    RunData& d = *static_cast<RunData*>(data);
    for (uint32_t g = 0; g < d.goals.size(); ++g) {
        const Transform& bone = c.out[d.target.rig->goals[g].bone];
        d.goals[g] = {true, bone.t, bone.q, 1.0f, 1.0f};
    }
    for (uint32_t i = 0; i < d.run_chains.size(); ++i) {
        const RunChain& run = d.run_chains[i];
        Goal& goal = d.goals[run.chain.goal];
        goal.enabled = run.settings.enabled != 0;
        if (run.settings.chain_position_alpha > 1.0e-4f)
            goal.position = dmath::lerp(goal.position, limb_end(c, d.target, run.chain, nullptr),
                                        run.settings.chain_position_alpha);
        if (run.settings.chain_rotation_alpha > 1.0e-4f)
            goal.rotation = anim::quat_nlerp(goal.rotation, limb_rotation(c, d.target, run.chain, nullptr),
                                             run.settings.chain_rotation_alpha);
    }
}

void run_solve(Context& c, void* data, float)
{
    RunData& d = *static_cast<RunData*>(data);
    for (uint32_t i = 0; i < d.run_chains.size(); ++i) {
        const RunChain& run = d.run_chains[i];
        if (!run.settings.override_goal_alpha) continue;
        d.goals[run.chain.goal].position_alpha = run.settings.final_position_alpha;
        d.goals[run.chain.goal].rotation_alpha = run.settings.final_rotation_alpha;
    }
    for (uint32_t g = 0; g < d.goals.size(); ++g) {
        const Goal& goal = d.goals[g];
        d.inputs[g] = {goal.enabled,        AGES_IK_SPACE_MODEL,  AGES_IK_SPACE_MODEL, goal.position_alpha,
                       goal.rotation_alpha, goal.position,        goal.rotation};
    }
    rig::Pose pose = {c.out, d.local.data(), d.mark.data()};
    d.processor.solve(&pose, d.inputs.data(), d.states.data(), Transform());
}

bool run_save(const void* data, BlobWriter& w)
{
    const RunData& d = *static_cast<const RunData*>(data);
    for (uint32_t s = 0; s < d.processor.solver_count(); ++s) {
        const Array<rig::LimbLink>& links = d.processor.solver(s).links;
        w.put(links.size());
        for (uint32_t l = 0; l < links.size(); ++l) {
            w.put(links[l].real_bend_dir);
            w.put(links[l].base_bend_dir);
        }
    }
    return w.ok();
}

ages_result run_load(void* data, BlobReader& r)
{
    RunData& d = *static_cast<RunData*>(data);
    for (uint32_t s = 0; s < d.processor.solver_count(); ++s) {
        Array<rig::LimbLink>& links = d.processor.solver(s).links;
        uint32_t count = 0;
        if (r.get(&count) < 0 || count != links.size()) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t l = 0; l < count; ++l)
            if (r.get(&links[l].real_bend_dir) < 0 || r.get(&links[l].base_bend_dir) < 0)
                return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

void run_reset(void* data)
{
    RunData& d = *static_cast<RunData*>(data);
    for (uint32_t s = 0; s < d.processor.solver_count(); ++s) {
        Array<rig::LimbLink>& links = d.processor.solver(s).links;
        for (uint32_t l = 0; l < links.size(); ++l) links[l].real_bend_dir = links[l].base_bend_dir = ages_vec3{};
    }
}

/* ---- IK chains ---------------------------------------------------------------- */
struct IkChain {
    GoalChain chain;
    ages_rt_ik_chain settings;
};

struct IkData {
    const IkTarget* target;
    Array<IkChain> chains;
};

bool ik_create(Host host, Context& c, const OpDef& def, const IkTarget* parent, void** data)
{
    IkData* d = host.create<IkData>();
    if (!d) return false;
    *data = d;
    d->target = parent;
    d->chains.init(host, AGES_MEM_STATE);
    if (!parent) return false;
    const auto* items = static_cast<const ages_rt_ik_chain*>(def.items);
    for (uint32_t i = 0; i < parent->rig->chain_count; ++i) {
        IkChain chain = {};
        if (!resolve_goal_chain(c, *parent, int32_t(i), &chain.chain)) continue;
        ages_rt_ik_chain& s = chain.settings;
        s.enabled = 1;
        s.blend_to_source_translation = 1.0f;
        for (float& w : s.blend_to_source_weights) w = 1.0f;
        s.static_rotation_offset = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
        s.scale_vertical = 1.0f;
        s.extension = 1.0f;
        for (uint32_t k = 0; k < def.item_count; ++k)
            if (def.item_chains[k] == parent->target_chain[i]) s = items[k];
        if (!d->chains.push(chain)) return false;
    }
    return d->chains.size() != 0;
}

void ik_destroy(Host host, void* data) { host.destroy(static_cast<IkData*>(data)); }

void ik_run(Context& c, void* data, float)
{
    IkData& d = *static_cast<IkData*>(data);
    const IkTarget& ik = *d.target;
    for (uint32_t i = 0; i < d.chains.size(); ++i) {
        const IkChain& chain = d.chains[i];
        const ages_rt_ik_chain& s = chain.settings;

        ages_quat source_rotation;
        ages_quat rotation = limb_rotation(c, ik, chain.chain, &source_rotation);
        const float rotation_blend = s.blend_to_source * s.blend_to_source_rotation;
        if (rotation_blend > 1.0e-4f) rotation = anim::quat_nlerp(rotation, source_rotation, rotation_blend);
        rotation = anim::quat_normalize(rotation * s.static_rotation_offset);

        ages_vec3 start;
        ages_vec3 position = limb_end(c, ik, chain.chain, &start);
        const float blend = s.blend_to_source * s.blend_to_source_translation;
        if (blend > 1.0e-4f) {
            const ResolvedChain& sc = c.source.chains.chains[chain.chain.source_chain];
            ages_vec3 source = c.source_pose[c.source.chains.bones[sc.first + sc.count - 1]].t;
            if (s.apply_pelvis_offset_to_source_goals)
                source = source + scale_horizontal_vertical(c.space, c.pelvis.translation_delta,
                                                            c.pelvis.affect_ik_horizontal,
                                                            c.pelvis.affect_ik_vertical);
            float weights[3];
            for (int k = 0; k < 3; ++k) weights[k] = blend * s.blend_to_source_weights[k];
            position = position + scale_space_axes(c.space, source - position, weights);
        }
        position = position + s.static_offset;
        position = position + rotation * s.static_local_offset;
        position = scale_horizontal_vertical(c.space, position, 1.0f, s.scale_vertical);
        if (anim::absf(s.extension - 1.0f) > 1.0e-8f) position = start + (position - start) * s.extension;

        ik.goals[chain.chain.goal] = {s.enabled != 0, position, rotation, 1.0f, 1.0f};
    }
}

}  // namespace

const OpType kRunIkOp = {run_create, run_destroy, nullptr,  nullptr,  run_before_children, run_solve,
                         nullptr,    run_reset,   run_save, run_load, run_ik_target,       nullptr};

const OpType kIkChainsOp = {ik_create, ik_destroy, nullptr, nullptr, nullptr, ik_run,
                            nullptr,   nullptr,    nullptr, nullptr, nullptr, nullptr};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
