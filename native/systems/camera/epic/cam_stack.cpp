// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Core/{TransientBlendStack,BlendStack,PersistentBlendStack,DefaultRoot}CameraNode.cpp,
//             Private/Services/OrientationInitializationService.cpp,
//             Private/Nodes/Collision/CollisionPushCameraNode.cpp (async trace ordering)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

namespace dm = ages::dmath;
using ages::camera::dasin;

// TODO(camera M3): rig merging (AGES_CAMERA_TRANSITION_ALLOW_MERGE) is a normal push.

namespace {

constexpr uint32_t kDone = 0xFFFFFFFFu;
constexpr uint64_t kNoViewBits = 0x0000FFFFFFFFFFFFull;  // src/ puts the view slot above

const ages_camera_query_result* find_answer(const ages_camera_epic_queries* q, uint64_t id)
{
    for (uint32_t i = 0; i < q->answer_count && i < AGES_CAMERA_MAX_QUERIES; ++i) {
        if ((q->answers[i].id & kNoViewBits) == id) return &q->answers[i];
    }
    return nullptr;
}

void ask(ages_camera_epic_queries* q, const ages_camera_query& query)
{
    if (q->count < AGES_CAMERA_MAX_QUERIES) q->wanted[q->count++] = query;
}

// Runs rig nodes [first, count). Returns kDone, or the index of the same-frame
// collision node it stopped at (its query is asked, nothing applied yet).
uint32_t run_nodes(const ages_camera_epic_stack* stack, ages_camera_epic_entry* entry, const ages_camera_epic_set* set,
                   const ages_camera_rig* rig, ages_camera_epic_node_context* nc, const ages_camera_epic_run* run,
                   ages_camera_pose* pose, uint32_t first, bool resumed, bool stop_at_same_frame)
{
    for (uint32_t n = first; n < rig->node_count && n < AGES_CAMERA_MAX_NODES; ++n) {
        if (rig->first_node + n >= set->node_count) break;
        const ages_camera_node* node = &set->nodes[rig->first_node + n];
        if (node->type != AGES_CAMERA_NODE_COLLISION_PUSH) {
            ages_camera_epic_run_node(node, nc, &entry->nodes[n], pose);
            continue;
        }

        ages_camera_node bound;
        ages_camera_epic_bind_node(node, nc, &bound);
        ages_camera_query query = {};
        if (!ages_camera_epic_collision_query(&bound, nc, pose, &query)) continue;
        query.id = (static_cast<uint64_t>(stack->layer & 0xFFu) << 40) | ((entry->id & 0xFFFFFFFFull) << 8) | n;
        query.context = nc->context->handle;

        const bool same_frame = stack->layer == AGES_CAMERA_LAYER_GLOBAL &&
                                (bound.flags & AGES_CAMERA_COLLISION_SAME_FRAME) != 0;
        const bool resuming_here = resumed && n == first;
        if (same_frame && stop_at_same_frame && !resuming_here) {
            query.flags = AGES_CAMERA_QUERY_SAME_FRAME;
            ask(run->queries, query);
            return n;
        }

        // Same frame: the answer to the query just asked. Otherwise: last frame's.
        const ages_camera_query_result* answer = find_answer(run->queries, query.id);
        const bool hit = answer != nullptr && (answer->flags & AGES_CAMERA_RESULT_HIT) != 0;
        const float push = hit ? 1.0f - ages::camera::clampf(answer->fraction, 0.0f, 1.0f) : 0.0f;
        entry->push_factor = ages_camera_epic_collision_apply(&bound, nc, &entry->nodes[n], hit ? 1u : 0u, push,
                                                              query.start, pose);
        if (!same_frame) {
            query.flags = AGES_CAMERA_QUERY_NEXT_FRAME;
            ask(run->queries, query);
        }
    }
    return kDone;
}

// The entry's rig, and node state reset if the rig's layout changed under it.
const ages_camera_rig* resolve(ages_camera_epic_entry* e, const ages_camera_epic_set* set)
{
    const ages_camera_rig* rig = ages_camera_epic_find_rig(set, e->rig);
    if (rig != nullptr && set->rig_layout_hashes != nullptr) {
        const uint32_t hash = set->rig_layout_hashes[rig - set->rigs];
        if (hash != e->layout_hash) {
            __builtin_memset(e->nodes, 0, sizeof(e->nodes));
            e->layout_hash = hash;
            e->flags |= AGES_CAMERA_EPIC_ENTRY_FIRST_FRAME;
        }
    }
    return rig;
}

ages_camera_epic_node_context make_context(const ages_camera_epic_env* env, const ages_camera_epic_run* run,
                                           const ages_camera_epic_entry* e, const ages_camera_epic_set* set,
                                           const ages_camera_epic_context* context)
{
    ages_camera_epic_node_context nc = {};
    nc.space = env->space;
    nc.context = context;
    nc.set = set;
    nc.dt = run->dt;
    nc.aspect = run->aspect;
    nc.flags = run->flags & AGES_CAMERA_EPIC_CUT;
    if (context->flags & AGES_CAMERA_CONTEXT_CUT) nc.flags |= AGES_CAMERA_EPIC_CUT;
    if (e->flags & AGES_CAMERA_EPIC_ENTRY_FIRST_FRAME) nc.flags |= AGES_CAMERA_EPIC_FIRST_FRAME;
    nc.fov_axis = set->fov_axis;
    nc.view_variables = run->view_variables;
    nc.view_variable_count = run->view_variable_count;
    nc.rng_seed = run->rng_seed ^ static_cast<uint32_t>(e->id);
    return nc;
}

// Yaw and pitch that look along `direction`; leaves `rotation` alone if it is null.
void look_along(const ages_space* space, ages_vec3 direction, ages_vec3* rotation)
{
    if (!(dm::length_sq(direction) > 1.0e-8f)) return;
    const ages_vec3 d = dm::normalize(direction);
    rotation->y = dasin(dm::dot(d, space->up));
    rotation->x = dm::atan2(dm::dot(d, space->right), dm::dot(d, space->forward));
    rotation->z = 0.0f;
}

// How the new entry's control rotation starts. NONE keeps the current one (the
// source starts its input node at zero instead).
ages_vec3 initial_rotation(const ages_space* space, int32_t mode, ages_vec3 current,
                           const ages_camera_pose* previous, const ages_camera_epic_context* previous_context,
                           const ages_camera_epic_context* context)
{
    ages_vec3 r = current;
    if (context == nullptr) return r;
    if (mode == AGES_CAMERA_ORIENT_CONTEXT_YAW_PITCH) {
        const ages_vec3 c = ages_camera_epic_rotation_from_quat(space, context->pivot.rot);
        return ages_vec3{c.x, c.y, 0.0f};
    }
    if (previous == nullptr || !(previous->flags & AGES_CAMERA_POSE_VALID)) return r;
    if (mode == AGES_CAMERA_ORIENT_PREVIOUS_YAW_PITCH) {
        const ages_vec3 p = ages_camera_epic_rotation_from_quat(space, previous->rotation);
        return ages_vec3{p.x, p.y, 0.0f};
    }
    if (mode == AGES_CAMERA_ORIENT_PREVIOUS_ABSOLUTE_TARGET || mode == AGES_CAMERA_ORIENT_PREVIOUS_RELATIVE_TARGET) {
        const ages_vec3 target = dm::add(previous->position, dm::scale(dm::quat_rotate(previous->rotation, space->forward),
                                                                       previous->target_distance));
        // Aimed from the new pivot: the new camera position is not known yet.
        ages_vec3 from = context->pivot.pos;
        if (mode == AGES_CAMERA_ORIENT_PREVIOUS_RELATIVE_TARGET && previous_context != nullptr) {
            from = previous_context->pivot.pos;
        }
        look_along(space, dm::sub(target, from), &r);
    }
    return r;
}

void drop_oldest(ages_camera_epic_stack* stack, uint32_t count)
{
    if (count == 0 || count > stack->count) return;
    __builtin_memmove(&stack->entries[0], &stack->entries[count],
                      (stack->count - count) * sizeof(stack->entries[0]));
    stack->count -= count;
}

}  // namespace

uint64_t ages_camera_epic_stack_push(ages_camera_epic_stack* stack, const ages_camera_epic_env* env, uint64_t asset_id,
                                     ages_camera_context context, uint32_t rig, uint32_t force,
                                     ages_vec3* view_control_rotation)
{
    const ages_camera_epic_set* to_set = env->find_set(env->user, asset_id);
    const ages_camera_rig* to_rig = ages_camera_epic_find_rig(to_set, rig);
    if (to_rig == nullptr) return 0;

    ages_camera_epic_entry* top = stack->count > 0 ? &stack->entries[stack->count - 1] : nullptr;
    if (top && !force && !(top->flags & AGES_CAMERA_EPIC_ENTRY_FROZEN) && top->context.id == context.id &&
        top->asset_id == asset_id && top->rig == rig) {
        return 0;
    }

    const ages_camera_transition* t = nullptr;
    const ages_camera_epic_context* previous_context = nullptr;
    ages_camera_pose previous = {};
    ages_vec3 control = *view_control_rotation;
    if (top) {
        const ages_camera_epic_set* from_set = env->find_set(env->user, top->asset_id);
        t = ages_camera_epic_find_transition(from_set, ages_camera_epic_find_rig(from_set, top->rig), to_set, to_rig);
        previous = top->result;
        previous_context = env->find_context(env->user, top->context);
        control = top->control_rotation;
    }
    const bool had_previous = top != nullptr;

    if (stack->count >= AGES_CAMERA_MAX_STACK) drop_oldest(stack, stack->count - AGES_CAMERA_MAX_STACK + 1);
    ages_camera_epic_entry* e = &stack->entries[stack->count++];
    __builtin_memset(e, 0, sizeof(*e));
    e->id = ++stack->next_id;
    e->asset_id = asset_id;
    e->context = context;
    e->rig = rig;
    e->layout_hash = to_set->rig_layout_hashes ? to_set->rig_layout_hashes[to_rig - to_set->rigs] : 0;
    e->flags = AGES_CAMERA_EPIC_ENTRY_FIRST_FRAME;
    if (had_previous && t) e->blend = t->blend;
    else e->blend.type = AGES_CAMERA_BLEND_POP;

    int32_t orientation = to_rig->initial_orientation;
    if (t && (t->flags & AGES_CAMERA_TRANSITION_OVERRIDE_ORIENT)) orientation = t->initial_orientation;
    e->control_rotation = initial_rotation(env->space, orientation, control, had_previous ? &previous : nullptr,
                                           previous_context, env->find_context(env->user, context));
    *view_control_rotation = e->control_rotation;

    if (t && (t->flags & AGES_CAMERA_TRANSITION_FREEZE_PREVIOUS)) {
        for (uint32_t i = 0; i + 1 < stack->count; ++i) stack->entries[i].flags |= AGES_CAMERA_EPIC_ENTRY_FROZEN;
    }
    return e->id;
}

void ages_camera_epic_stack_run_transient(ages_camera_epic_stack* stack, const ages_camera_epic_env* env,
                                          const ages_camera_epic_run* run, ages_camera_pose* pose)
{
    if (stack->count == 0) return;
    const ages_camera_pose base = *pose;

    // Run every live entry on its own copy of the incoming pose.
    for (uint32_t i = 0; i < stack->count; ++i) {
        ages_camera_epic_entry* e = &stack->entries[i];
        const ages_camera_epic_context* context = env->find_context(env->user, e->context);
        const ages_camera_epic_set* set = env->find_set(env->user, e->asset_id);
        if (!(e->flags & AGES_CAMERA_EPIC_ENTRY_FROZEN) && context != nullptr && set != nullptr) {
            const ages_camera_rig* rig = resolve(e, set);
            if (rig != nullptr) {
                ages_camera_epic_node_context nc = make_context(env, run, e, set, context);
                nc.control_rotation = &e->control_rotation;
                e->result = base;
                e->result.position = context->pivot.pos;
                e->result.rotation = context->pivot.rot;
                e->result.flags |= AGES_CAMERA_POSE_VALID;
                e->result.active_rig = rig->name;
                run_nodes(stack, e, set, rig, &nc, run, &e->result, 0, false, false);
                if (!(e->result.target_distance > 0.0f)) {
                    e->result.target_distance = dm::distance(e->result.position, context->pivot.pos);
                }
                e->flags &= ~static_cast<uint32_t>(AGES_CAMERA_EPIC_ENTRY_FIRST_FRAME);
            }
        }
        e->age += run->dt;
    }

    // Blend oldest to newest; a full, finished blend hides everything below it.
    uint32_t keep_from = 0;
    bool started = false;
    for (uint32_t i = 0; i < stack->count; ++i) {
        ages_camera_epic_entry* e = &stack->entries[i];
        uint32_t finished = 0;
        e->blend_factor = ages_camera_epic_blend_step(&e->blend, &e->blend_time, run->dt, &finished);
        if (!(e->result.flags & AGES_CAMERA_POSE_VALID)) continue;
        if (!started) {
            *pose = e->result;  // nothing older to blend from
            started = true;
        } else {
            ages_camera_epic_blend_apply(env->space, &e->blend, e->blend_factor, e->blend_time, run->aspect,
                                         env->find_context(env->user, e->context), pose, &e->result);
        }
        if (finished && e->blend_factor >= 1.0f) keep_from = i;
    }
    *run->control_rotation = stack->entries[stack->count - 1].control_rotation;
    drop_oldest(stack, keep_from);
}

uint32_t ages_camera_epic_stack_run_persistent(ages_camera_epic_stack* stack, const ages_camera_epic_env* env,
                                               const ages_camera_epic_run* run, ages_camera_pose* pose,
                                               uint32_t from, uint32_t stop_at_same_frame)
{
    const uint32_t start_entry = from ? (from - 1) >> 16 : 0;
    const uint32_t start_node = from ? (from - 1) & 0xFFFFu : 0;

    for (uint32_t i = start_entry; i < stack->count; ++i) {
        ages_camera_epic_entry* e = &stack->entries[i];
        const ages_camera_epic_context* context = env->find_context(env->user, e->context);
        const ages_camera_epic_set* set = env->find_set(env->user, e->asset_id);
        if (context == nullptr || set == nullptr) continue;
        const ages_camera_rig* rig = resolve(e, set);
        if (rig == nullptr) continue;

        ages_camera_epic_node_context nc = make_context(env, run, e, set, context);
        nc.control_rotation = run->control_rotation;
        const bool resumed = from != 0 && i == start_entry;
        const uint32_t stop = run_nodes(stack, e, set, rig, &nc, run, pose, resumed ? start_node : 0, resumed,
                                        stop_at_same_frame != 0);
        if (stop != kDone) return ((i << 16) | stop) + 1;
        e->flags &= ~static_cast<uint32_t>(AGES_CAMERA_EPIC_ENTRY_FIRST_FRAME);
        e->blend_factor = 1.0f;
        e->age += run->dt;
    }
    return kDone;
}
