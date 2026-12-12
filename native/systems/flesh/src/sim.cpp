// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Per-asset derived data and the per-instance step (DESIGN section 5). The tet
// kernels, damping and friction are the ported code in epic/solver/.
#include "internal.hpp"

#include "ages/core/dmath.hpp"
#include "src/fmath.hpp"

namespace ages {
namespace flesh {
namespace {

constexpr uint32_t kTetGrain = 40u; // tets per parallel range

template <class T>
const T* section(const AssetEntry& asset, AssetSection s)
{
    return static_cast<const T*>(asset.asset.section[s]);
}

template <class T>
bool sized(Host host, Array<T>& array, uint32_t count, const T& fill)
{
    array.init(host, AGES_MEM_STATE);
    if (!array.resize(count)) return false;
    for (uint32_t i = 0; i < count; ++i) array[i] = fill;
    return true;
}

// Transform with positions already in metres.
struct Xform {
    ages_quat rot;
    ages_vec3 pos, scale;
};

Xform metres(const ages_transform& t, float m) { return Xform{t.rot, dmath::scale(t.pos, m), t.scale}; }

ages_vec3 apply(const Xform& t, ages_vec3 p)
{
    return dmath::add(t.pos, dmath::quat_rotate(t.rot, dmath::mul(t.scale, p)));
}

ages_vec3 unapply(const Xform& t, ages_vec3 p)
{
    const ages_vec3 r = dmath::quat_rotate(dmath::quat_conjugate(t.rot), dmath::sub(p, t.pos));
    return ages_vec3{t.scale.x != 0.0f ? r.x / t.scale.x : 0.0f,
                     t.scale.y != 0.0f ? r.y / t.scale.y : 0.0f,
                     t.scale.z != 0.0f ? r.z / t.scale.z : 0.0f};
}

// Everything needed to skin rest points of one step item.
struct Skin {
    const ages_transform* bones;  // instance order, component space, host units
    const ages_transform* bind;   // asset order, metres
    const uint32_t* bone_map;     // asset -> instance
    uint32_t bone_count;          // asset bones
    Xform component;
    float meters_per_unit;

    ages_vec3 bone_point(uint32_t bone, ages_vec3 rest) const
    {
        const Xform b = {bind[bone].rot, bind[bone].pos, bind[bone].scale};
        return apply(metres(bones[bone_map[bone]], meters_per_unit), unapply(b, rest));
    }

    // World position of a rest point under up to 4 influences (or the component only).
    ages_vec3 point(const ages_flesh_influence* influence, ages_vec3 rest) const
    {
        ages_vec3 sum{0.0f, 0.0f, 0.0f};
        float total = 0.0f;
        if (influence && bone_count) {
            for (int k = 0; k < 4; ++k) {
                const float w = influence->weights[k];
                if (!(w > 0.0f)) continue;
                sum = dmath::add(sum, dmath::scale(bone_point(influence->bones[k], rest), w));
                total += w;
            }
        }
        const ages_vec3 local = total > 0.0f ? dmath::scale(sum, 1.0f / total) : rest;
        return apply(component, local);
    }
};

bool finite3(ages_vec3 v)
{
    return fabsolute(v.x) < 1e30f && fabsolute(v.y) < 1e30f && fabsolute(v.z) < 1e30f;
}

void set_scale(Instance* instance, const AssetEntry& asset, float scale)
{
    const float inverse = 1.0f / scale;
    for (uint32_t t = 0; t < asset.asset.header->tet_count; ++t) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) instance->dm_inv[t].m[i][j] = asset.dm_inv_rest[t].m[i][j] * inverse;
        instance->rest_volume[t] = asset.rest_volume[t] * scale * scale * scale;
    }
    instance->scale = scale;
}

void skin_targets(Instance* instance, const AssetEntry& asset, const Skin& skin)
{
    const AssetHeader& header = *asset.asset.header;
    const ages_vec3* rest = section<ages_vec3>(asset, kRest);
    const float* inv_mass = section<float>(asset, kInvMass);
    const ages_flesh_influence* influences = section<ages_flesh_influence>(asset, kInfluences);
    for (uint32_t v = 0; v < header.vertex_count; ++v)
        if (inv_mass[v] == 0.0f)
            instance->kinematic_target[v] = skin.point(influences ? influences + v : nullptr, rest[v]);
    const ages_flesh_attachment* attachments = section<ages_flesh_attachment>(asset, kAttachments);
    for (uint32_t i = 0; i < header.attachment_count; ++i) {
        const ages_flesh_attachment& a = attachments[i];
        const ages_vec3 local = skin.bone_count ? skin.bone_point(a.bone, rest[a.vertex]) : rest[a.vertex];
        instance->attach_target[i] = apply(skin.component, local);
    }
}

void reset_to_pose(Instance* instance, const AssetEntry& asset, const Skin& skin)
{
    const AssetHeader& header = *asset.asset.header;
    const ages_vec3* rest = section<ages_vec3>(asset, kRest);
    const ages_flesh_influence* influences = section<ages_flesh_influence>(asset, kInfluences);
    for (uint32_t v = 0; v < header.vertex_count; ++v) {
        instance->x[v] = skin.point(influences ? influences + v : nullptr, rest[v]);
        instance->p[v] = instance->x[v];
        instance->v[v] = ages_vec3{0.0f, 0.0f, 0.0f};
        instance->kinematic_prev[v] = instance->x[v];
    }
    for (uint32_t i = 0; i < header.attachment_count; ++i) instance->attach_target_prev[i] = instance->attach_target[i];
}

// Moves the state by `share` of the component's motion from `from` to `to`
// without creating velocity.
void carry(Instance* instance, const AssetEntry& asset, const Xform& from, const Xform& to, float share)
{
    if (!(share > 0.0f)) return;
    const AssetHeader& header = *asset.asset.header;
    const ages_quat turn = dmath::quat_normalize(dmath::quat_mul(to.rot, dmath::quat_conjugate(from.rot)));
    auto move = [&](ages_vec3 p) {
        const ages_vec3 moved = dmath::add(to.pos, dmath::quat_rotate(turn, dmath::sub(p, from.pos)));
        return dmath::lerp(p, moved, share);
    };
    for (uint32_t v = 0; v < header.vertex_count; ++v) {
        instance->x[v] = move(instance->x[v]);
        instance->kinematic_prev[v] = move(instance->kinematic_prev[v]);
        instance->v[v] = dmath::lerp(instance->v[v], dmath::quat_rotate(turn, instance->v[v]), share);
    }
    for (uint32_t i = 0; i < header.attachment_count; ++i)
        instance->attach_target_prev[i] = move(instance->attach_target_prev[i]);
}

ages_vec3 centroid(const ages_vec3* x, const uint32_t* vertices, uint32_t count)
{
    ages_vec3 sum{0.0f, 0.0f, 0.0f};
    for (uint32_t i = 0; i < count; ++i) sum = dmath::add(sum, x[vertices[i]]);
    return count ? dmath::scale(sum, 1.0f / float(count)) : sum;
}

// Activation per muscle (host value, or from the origin-insertion length), then the
// muscle tets' rest shapes. A negative host value asks for the length-based one,
// measured between the centroids of the origin and insertion vertices (5.9 uses one
// vertex at each end).
void update_muscles(Instance* instance, const AssetEntry& asset, const ages_flesh_step_frame& frame,
                    const ages_flesh_step_item& item)
{
    const AssetHeader& header = *asset.asset.header;
    if (!header.muscle_count) return;
    const bool off = (instance->params.flags & AGES_FLESH_PARAM_NO_MUSCLES) != 0;
    const MuscleRecord* muscles = section<MuscleRecord>(asset, kMuscles);
    const uint32_t* vertices = section<uint32_t>(asset, kMuscleVerts);
    for (uint32_t m = 0; m < header.muscle_count; ++m) {
        const MuscleRecord& muscle = muscles[m];
        float activation = -1.0f;
        if (item.activation_count) activation = frame.activations[item.activation_offset + m];
        if (!(activation >= 0.0f)) {
            const uint32_t* first = vertices + muscle.first_vert;
            const ages_vec3 origin = centroid(instance->x.data(), first, muscle.origin_count);
            const ages_vec3 insertion = centroid(instance->x.data(), first + muscle.origin_count, muscle.insertion_count);
            const float rest_length = muscle.rest_length * instance->scale;
            const float ratio = rest_length > 0.0f ? dmath::distance(origin, insertion) / rest_length : 1.0f;
            activation = length_based_activation(ratio, muscle.length_ratio_threshold);
        }
        activation = !(activation > 0.0f) || off ? 0.0f : (activation > 1.0f ? 1.0f : activation);
        instance->activation[m] = activation;
        instance->muscle_ratio[m] = 1.0f - activation * (1.0f - muscle.fiber_length_ratio_at_max);
    }
    const uint32_t* tet_muscle = section<uint32_t>(asset, kTetMuscle);
    const Mat3* fibers = section<Mat3>(asset, kFibers);
    if (!tet_muscle || !fibers) return;
    const float inverse = 1.0f / instance->scale;
    for (uint32_t t = 0; t < header.tet_count; ++t) {
        const uint32_t m = tet_muscle[t];
        if (m == AGES_FLESH_INDEX_NONE) continue;
        Mat3 base = asset.dm_inv_rest[t];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) base.m[i][j] *= inverse;
        instance->dm_inv[t] = muscle_dm_inv(base, fibers[t], instance->muscle_ratio[m], muscles[m].contraction_volume_scale);
    }
}

struct ColorJob {
    const TetSet* set;
    const Particles* particles;
    float h;
    uint32_t first;
};

void AGES_CALL color_range(void* user, uint32_t begin, uint32_t end, uint32_t)
{
    const ColorJob& job = *static_cast<const ColorJob*>(user);
    solve_tets(*job.set, *job.particles, job.h, job.first + begin, job.first + end);
}

} // namespace

bool sim_prepare_asset(Host host, AssetEntry* entry)
{
    const AssetHeader& header = *entry->asset.header;
    const Mat3 zero = {{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}};
    if (!sized(host, entry->dm_inv_rest, header.tet_count, zero) || !sized(host, entry->rest_volume, header.tet_count, 0.0f) ||
        !sized(host, entry->mu, header.tet_count, 0.0f) || !sized(host, entry->lambda, header.tet_count, 0.0f))
        return false;
    const ages_vec3* rest = section<ages_vec3>(*entry, kRest);
    const auto* tets = static_cast<const uint32_t(*)[4]>(entry->asset.section[kTets]);
    const float* young = section<float>(*entry, kYoung);
    const uint32_t* tet_muscle = section<uint32_t>(*entry, kTetMuscle);
    const Mat3* fibers = section<Mat3>(*entry, kFibers);
    const MuscleRecord* muscles = section<MuscleRecord>(*entry, kMuscles);
    const float nu = header.poisson_ratio;
    for (uint32_t t = 0; t < header.tet_count; ++t) {
        const Mat3 dm = tet_edges(rest, tets[t]);
        Mat3 inverse;
        // A singular tet keeps volume 0 and is skipped by the solver.
        if (!mat3_inverse(dm, &inverse)) continue;
        if (tet_muscle && fibers && tet_muscle[t] != AGES_FLESH_INDEX_NONE)
            inverse = inflate_dm_inv(inverse, fibers[t], muscles[tet_muscle[t]].inflation_volume_scale);
        entry->dm_inv_rest[t] = inverse;
        entry->rest_volume[t] = fabsolute(mat3_det(dm)) / 6.0f;
        entry->mu[t] = young[t] / (2.0f * (1.0f + nu));
        entry->lambda[t] = young[t] * nu / ((1.0f + nu) * (1.0f - 2.0f * nu));
    }
    return true;
}

bool sim_init_instance(Host host, Instance* instance, const AssetEntry& asset)
{
    const AssetHeader& header = *asset.asset.header;
    const ages_vec3 zero{0.0f, 0.0f, 0.0f};
    const uint32_t n = header.vertex_count;
    const Mat3 identity = mat3_identity();
    if (!sized(host, instance->bone_map, header.bone_count, 0u) || !sized(host, instance->x, n, zero) ||
        !sized(host, instance->v, n, zero) || !sized(host, instance->p, n, zero) ||
        !sized(host, instance->kinematic_prev, n, zero) || !sized(host, instance->kinematic_target, n, zero) ||
        !sized(host, instance->dm_inv, header.tet_count, identity) ||
        !sized(host, instance->rest_volume, header.tet_count, 0.0f) ||
        !sized(host, instance->multipliers, header.tet_count * 2u, 0.0f) ||
        !sized(host, instance->activation, header.muscle_count, 0.0f) ||
        !sized(host, instance->muscle_ratio, header.muscle_count, 1.0f) ||
        !sized(host, instance->attach_target_prev, header.attachment_count, zero) ||
        !sized(host, instance->attach_target, header.attachment_count, zero) ||
        !sized(host, instance->attach_multipliers, header.attachment_count, zero) ||
        !sized(host, instance->link_multipliers, header.volume_link_count, 0.0f))
        return false;
    for (uint32_t b = 0; b < header.bone_count; ++b) instance->bone_map[b] = b;
    instance->scale = 0.0f;
    instance->has_previous = false;
    instance->state_flags = 0;
    instance->time = 0.0;
    instance->bounds_min = zero;
    instance->bounds_max = zero;
    return true;
}

ages_result sim_step(Host host, Instance* instance, const AssetEntry& asset,
                     const ages_flesh_step_frame& frame, const ages_flesh_step_item& item, bool may_fan_out)
{
    const AssetHeader& header = *asset.asset.header;
    const uint32_t n = header.vertex_count;
    if (instance->flags & AGES_FLESH_INSTANCE_DISABLED) {
        instance->state_flags = 0;
        return AGES_OK;
    }
    const float m = host.space().meters_per_unit;
    const float scale = item.component_to_world.scale.x;
    if (!(scale > 1e-4f && scale < 1e4f) || !(item.dt >= 0.0f && item.dt < 1e4f)) return AGES_ERR_INVALID_ARG;
    if (fabsolute(scale - instance->scale) > 1e-4f * scale) set_scale(instance, asset, scale);

    Skin skin;
    skin.bones = frame.bones ? frame.bones + item.bone_offset : nullptr;
    skin.bind = section<ages_transform>(asset, kBindPose);
    skin.bone_map = instance->bone_map.data();
    skin.bone_count = skin.bones ? header.bone_count : 0u;
    skin.component = metres(item.component_to_world, m);
    skin.meters_per_unit = m;
    skin_targets(instance, asset, skin);

    uint32_t state = AGES_FLESH_STATE_ENABLED;
    // AGES_FLESH_CMD_RESET clears has_previous; state_flags only reports.
    const bool reset = !instance->has_previous || (item.flags & AGES_FLESH_STEP_RESET);
    if (reset) {
        reset_to_pose(instance, asset, skin);
        state |= AGES_FLESH_STATE_RESET;
    } else {
        const Xform from = metres(instance->component_to_world, m);
        const Xform& to = skin.component;
        bool teleport = (item.flags & AGES_FLESH_STEP_TELEPORT) != 0;
        if (instance->teleport_distance > 0.0f && dmath::distance(from.pos, to.pos) > instance->teleport_distance * m)
            teleport = true;
        if (instance->teleport_rotation > 0.0f) {
            const float d = from.rot.x * to.rot.x + from.rot.y * to.rot.y + from.rot.z * to.rot.z + from.rot.w * to.rot.w;
            if (fabsolute(d) < dmath::cos(0.5f * instance->teleport_rotation)) teleport = true;
        }
        if (teleport) state |= AGES_FLESH_STATE_TELEPORTED;
        float felt = item.velocity_scale < 0.0f ? 0.0f : (item.velocity_scale > 1.0f ? 1.0f : item.velocity_scale);
        if (teleport || (item.flags & AGES_FLESH_STEP_NO_SIMULATE)) felt = 0.0f;
        carry(instance, asset, from, to, 1.0f - felt);
    }

    const float* inv_mass = section<float>(asset, kInvMass);
    const float max_dt = frame.max_dt > 0.0f ? frame.max_dt : 1.0f / 30.0f;
    const float dt = item.dt < max_dt ? item.dt : max_dt;
    const bool simulate = dt > 0.0f && !(item.flags & AGES_FLESH_STEP_NO_SIMULATE);
    if (simulate) {
        update_muscles(instance, asset, frame, item);
        const uint32_t substeps = instance->params.substeps;
        const float h = dt / float(substeps);
        const DampingStep damping = global_damping(instance->params.damping, h);
        const ages_vec3 gravity = dmath::scale(item.gravity, m);
        const float stiffness = instance->params.stiffness_scale;
        const uint32_t* color_start = section<uint32_t>(asset, kColorStart);

        TetSet set;
        set.count = header.tet_count;
        set.tets = static_cast<const uint32_t(*)[4]>(asset.asset.section[kTets]);
        set.dm_inv = instance->dm_inv.data();
        // stiffness_scale enters as a volume factor: compliance is 1 / (k V).
        set.rest_volume = instance->rest_volume.data();
        set.mu = asset.mu.data();
        set.lambda = asset.lambda.data();
        set.alpha_j = section<float>(asset, kAlphaJ);
        set.multipliers = instance->multipliers.data();
        set.two_sided_volume = (instance->params.flags & AGES_FLESH_PARAM_TWO_SIDED_VOLUME) != 0;
        const Particles particles = {instance->p.data(), inv_mass, n};
        const bool fan_out = may_fan_out && !(instance->flags & AGES_FLESH_INSTANCE_SERIAL) && host.frame_parallel();
        if (stiffness != 1.0f)
            for (uint32_t t = 0; t < header.tet_count; ++t) instance->rest_volume[t] *= stiffness;

        for (uint32_t s = 0; s < substeps; ++s) {
            const float alpha = float(s + 1) / float(substeps);
            damp_local(instance->x.data(), instance->v.data(), inv_mass, n, instance->params.local_damping);
            for (uint32_t v = 0; v < n; ++v) {
                if (inv_mass[v] == 0.0f) {
                    instance->p[v] = dmath::lerp(instance->kinematic_prev[v], instance->kinematic_target[v], alpha);
                } else {
                    const ages_vec3 velocity = dmath::add(instance->v[v], dmath::scale(gravity, h));
                    instance->p[v] = dmath::add(instance->x[v], dmath::scale(velocity, damping.integrated));
                }
            }
            for (uint32_t i = 0; i < instance->multipliers.size(); ++i) instance->multipliers[i] = 0.0f;
            for (uint32_t i = 0; i < instance->link_multipliers.size(); ++i) instance->link_multipliers[i] = 0.0f;
            for (uint32_t i = 0; i < instance->attach_multipliers.size(); ++i)
                instance->attach_multipliers[i] = ages_vec3{0.0f, 0.0f, 0.0f};

            for (uint32_t it = 0; it < instance->params.iterations; ++it) {
                for (uint32_t c = 0; c < header.color_count; ++c) {
                    ColorJob job = {&set, &particles, h, color_start[c]};
                    const uint32_t count = color_start[c + 1] - color_start[c];
                    if (fan_out && count > kTetGrain)
                        host.api()->parallel_for(host.api()->user, count, kTetGrain, color_range, &job);
                    else
                        color_range(&job, 0, count, 0);
                }
                if (!(instance->params.flags & AGES_FLESH_PARAM_NO_ATTACHMENTS))
                    sim_solve_attachments(instance, asset, h, alpha);
                sim_solve_volume_links(instance, asset, h);
                if (!(instance->params.flags & AGES_FLESH_PARAM_NO_COLLISION) && item.collider_count)
                    sim_solve_collisions(instance, asset, frame.colliders + item.collider_offset, item.collider_count, m);
            }
            const float inverse_h = 1.0f / h;
            for (uint32_t v = 0; v < n; ++v) {
                instance->v[v] = dmath::scale(dmath::sub(instance->p[v], instance->x[v]), inverse_h);
                instance->x[v] = instance->p[v];
            }
        }
        if (stiffness != 1.0f)
            for (uint32_t t = 0; t < header.tet_count; ++t)
                instance->rest_volume[t] = asset.rest_volume[t] * instance->scale * instance->scale * instance->scale;
        instance->time += double(dt);
    } else {
        for (uint32_t v = 0; v < n; ++v)
            if (inv_mass[v] == 0.0f) instance->x[v] = instance->kinematic_target[v];
    }

    bool finite = true;
    for (uint32_t v = 0; v < n && finite; ++v) finite = finite3(instance->x[v]) && finite3(instance->v[v]);
    if (!finite) {
        reset_to_pose(instance, asset, skin);
        state |= AGES_FLESH_STATE_RESET;
    }
    ages_vec3 low = n ? instance->x[0] : ages_vec3{0.0f, 0.0f, 0.0f}, high = low;
    for (uint32_t v = 0; v < n; ++v) {
        const ages_vec3 p = instance->x[v];
        low = ages_vec3{p.x < low.x ? p.x : low.x, p.y < low.y ? p.y : low.y, p.z < low.z ? p.z : low.z};
        high = ages_vec3{p.x > high.x ? p.x : high.x, p.y > high.y ? p.y : high.y, p.z > high.z ? p.z : high.z};
        instance->kinematic_prev[v] = instance->kinematic_target[v];
    }
    for (uint32_t i = 0; i < header.attachment_count; ++i) instance->attach_target_prev[i] = instance->attach_target[i];
    instance->bounds_min = low;
    instance->bounds_max = high;
    instance->component_to_world = item.component_to_world;
    instance->has_previous = true;
    instance->state_flags = state;
    return AGES_OK;
}

} // namespace flesh
} // namespace ages
