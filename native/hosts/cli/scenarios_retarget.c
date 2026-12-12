/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_retarget: two procedural skeletons with different proportions, names,
 * bone axes and bind poses. Their rigs come from rig_auto_create and the chain
 * map from chain_auto_map; 32 retarget instances (with ops that keep history)
 * feed 32 IK instances. Every output pose and curve goes into the trace. The
 * anim library cooks the skeletons. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_anim.h"
#include "ages/ages_retarget.h"
#include "scenarios.h"
#include "scenarios_retarget_settings.h"

#define SOURCE_BONES 22
#define TARGET_BONES 20
#define INSTANCES 32
#define CHAIN_CAP 32
#define NAME_CAP 40
#define CURVE_CAP 4
#define PI 3.14159265f

#define SOURCE_SKELETON_ID 1ull
#define TARGET_SKELETON_ID 2ull
#define SOURCE_RIG_ID 3ull
#define TARGET_RIG_ID 4ull
#define RETARGETER_ID 5ull

typedef struct blob {
    void* data;
    uint64_t size;
} blob;

/* A bone's reference position in centimetres to the right, up and forward. */
typedef struct bone_spec {
    const char* name;
    int32_t parent;
    float right, up, forward;
} bone_spec;

static const bone_spec source_spec[SOURCE_BONES] = {
    {"root", -1, 0, 0, 0},          {"pelvis", 0, 0, 95, 0},        {"spine_01", 1, 0, 105, 0},
    {"spine_02", 2, 0, 118, 0},     {"spine_03", 3, 0, 131, 0},     {"neck_01", 4, 0, 148, 0},
    {"head", 5, 0, 158, 0},         {"clavicle_l", 4, -3, 143, 0},  {"upperarm_l", 7, -18, 143, 0},
    {"lowerarm_l", 8, -46, 143, -2}, {"hand_l", 9, -71, 143, 0},    {"clavicle_r", 4, 3, 143, 0},
    {"upperarm_r", 11, 18, 143, 0}, {"lowerarm_r", 12, 46, 143, -2}, {"hand_r", 13, 71, 143, 0},
    {"thigh_l", 1, -10, 92, 0},     {"calf_l", 15, -10, 50, 2},     {"foot_l", 16, -10, 9, 0},
    {"ball_l", 17, -10, 2, 12},     {"thigh_r", 1, 10, 92, 0},      {"calf_r", 19, 10, 50, 2},
    {"foot_r", 20, 10, 9, 0},
};

/* Longer legs, shorter spine, arms hanging in an A pose. */
static const bone_spec target_spec[TARGET_BONES] = {
    {"mixamorig:Hips", -1, 0, 128, 0},        {"mixamorig:Spine", 0, 0, 140, 0},
    {"mixamorig:Spine1", 1, 0, 154, 0},       {"mixamorig:Spine2", 2, 0, 168, 0},
    {"mixamorig:Neck", 3, 0, 187, 0},         {"mixamorig:Head", 4, 0, 198, 0},
    {"mixamorig:LeftShoulder", 3, -5, 182, 0}, {"mixamorig:LeftArm", 6, -22, 181, 0},
    {"mixamorig:LeftForeArm", 7, -45, 162, -2}, {"mixamorig:LeftHand", 8, -66, 143, 0},
    {"mixamorig:RightShoulder", 3, 5, 182, 0}, {"mixamorig:RightArm", 10, 22, 181, 0},
    {"mixamorig:RightForeArm", 11, 45, 162, -2}, {"mixamorig:RightHand", 12, 66, 143, 0},
    {"mixamorig:LeftUpLeg", 0, -12, 124, 0},  {"mixamorig:LeftLeg", 14, -12, 68, 3},
    {"mixamorig:LeftFoot", 15, -12, 12, 0},   {"mixamorig:RightUpLeg", 0, 12, 124, 0},
    {"mixamorig:RightLeg", 17, 12, 68, 3},    {"mixamorig:RightFoot", 18, 12, 12, 0},
};

typedef struct retarget_state {
    /* cooked once, registered on every image */
    blob skeletons[2], rigs[2], retargeter;
    ages_ik_instance ik[INSTANCES];
    ages_retarget_instance rt[INSTANCES];
    int32_t ik_goals[3]; /* left hand, right hand, right foot of the target rig */
    ages_transform source[INSTANCES * SOURCE_BONES];
    ages_transform target[INSTANCES * TARGET_BONES];
    ages_curve_value source_curves[INSTANCES * 2];
    ages_curve_value target_curves[INSTANCES * CURVE_CAP];
    uint32_t target_curve_counts[INSTANCES];
} retarget_state;

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    blob* b = (blob*)user;
    free(b->data);
    b->data = malloc((size_t)size); /* 16-byte aligned on 64-bit targets */
    if (!b->data) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(b->data, data, (size_t)size);
    b->size = size;
    return AGES_OK;
}

/* ---- maths in the host's axes ---------------------------------------------- */
static ages_vec3 add3(ages_vec3 a, ages_vec3 b)
{
    const ages_vec3 r = {a.x + b.x, a.y + b.y, a.z + b.z};
    return r;
}
static ages_vec3 scale3(ages_vec3 a, float s)
{
    const ages_vec3 r = {a.x * s, a.y * s, a.z * s};
    return r;
}
static ages_vec3 cross3(ages_vec3 a, ages_vec3 b)
{
    const ages_vec3 r = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return r;
}
static ages_quat axis_angle(ages_vec3 axis, float angle)
{
    const float s = sinf(angle * 0.5f);
    const ages_quat q = {axis.x * s, axis.y * s, axis.z * s, cosf(angle * 0.5f)};
    return q;
}
static ages_quat mul(ages_quat a, ages_quat b)
{
    const ages_quat r = {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                         a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                         a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                         a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    return r;
}
static ages_quat conjugate(ages_quat q)
{
    const ages_quat r = {-q.x, -q.y, -q.z, q.w};
    return r;
}
static ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = {q.x, q.y, q.z};
    const ages_vec3 t = scale3(cross3(u, v), 2.0f);
    return add3(add3(v, scale3(t, q.w)), cross3(u, t));
}
static ages_vec3 place(const ages_space* s, float right, float up, float forward)
{
    const float unit = 0.01f / s->meters_per_unit;
    return add3(add3(scale3(s->right, right * unit), scale3(s->up, up * unit)), scale3(s->forward, forward * unit));
}

/* Local reference pose of a skeleton whose every bone frame is turned by
 * `frame` from the host's axes. */
static void reference_pose(const ages_space* space, const bone_spec* spec, int count, ages_quat frame,
                           ages_transform* local)
{
    for (int i = 0; i < count; ++i) {
        const int32_t p = spec[i].parent;
        ages_vec3 offset = place(space, spec[i].right, spec[i].up, spec[i].forward);
        if (p >= 0) offset = add3(offset, scale3(place(space, spec[p].right, spec[p].up, spec[p].forward), -1.0f));
        memset(&local[i], 0, sizeof local[i]);
        local[i].pos = p >= 0 ? rotate(conjugate(frame), offset) : offset;
        local[i].rot.w = 1.0f;
        if (p < 0) local[i].rot = frame;
        local[i].scale.x = local[i].scale.y = local[i].scale.z = 1.0f;
    }
}

/* ---- assets ----------------------------------------------------------------- */
static ages_result cook_skeleton(ages_cli_env* env, const bone_spec* spec, int count, ages_quat frame, blob* out)
{
    ages_loader_plugin* anim = 0;
    ages_loader_binding binding;
    ages_result r = ages_loader_find("anim", &anim);
    if (r >= 0) r = ages_loader_get(anim, &binding);
    if (r < 0) return r;
    int32_t parents[SOURCE_BONES];
    const char* names[SOURCE_BONES];
    ages_transform local[SOURCE_BONES];
    for (int i = 0; i < count; ++i) {
        parents[i] = spec[i].parent;
        names[i] = spec[i].name;
    }
    reference_pose(env->space, spec, count, frame, local);
    ages_skeleton_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_SKELETON_DESC_VERSION;
    d.bone_count = (uint32_t)count;
    d.parents = parents;
    d.names = names;
    d.ref_local = local;
    const ages_writer w = {out, blob_write};
    return ((const ages_anim_api*)binding.api)->skeleton_cook(binding.ctx, &d, &w);
}

static ages_result register_blob(const ages_loader_binding* target, ages_asset_id id, const blob* b)
{
    const ages_retarget_api* api = (const ages_retarget_api*)target->api;
    return api->asset_register(target->ctx, id, b->data, b->size, AGES_ASSET_REG_COPY);
}

static ages_result cook_rig(const ages_loader_binding* target, ages_asset_id skeleton, blob* out)
{
    const ages_retarget_api* api = (const ages_retarget_api*)target->api;
    ages_rig_auto_result result;
    memset(&result, 0, sizeof result);
    result.size = sizeof result;
    result.version = AGES_RIG_AUTO_RESULT_VERSION;
    const ages_writer w = {out, blob_write};
    const ages_result r = api->rig_auto_create(target->ctx, skeleton, &result, &w);
    if (r < 0) return r;
    return result.chain_count >= 6 && result.goal_count == 4 ? AGES_OK : AGES_ERR_INTERNAL;
}

static ages_result cook_retargeter(const ages_loader_binding* target, blob* out)
{
    const ages_retarget_api* api = (const ages_retarget_api*)target->api;
    ages_plugin_ctx* ctx = target->ctx;
    ages_chain_pair pairs[CHAIN_CAP];
    uint32_t count = 0;
    ages_result r = api->chain_auto_map(ctx, SOURCE_RIG_ID, TARGET_RIG_ID, AGES_CHAIN_MAP_FUZZY, pairs, CHAIN_CAP,
                                        &count);
    if (r < 0) return r;
    static char names[CHAIN_CAP][2][NAME_CAP];
    ages_retarget_chain_map map[CHAIN_CAP];
    uint32_t mapped = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (pairs[i].source_chain < 0) continue;
        r = api->rig_name(ctx, TARGET_RIG_ID, 1, (uint32_t)pairs[i].target_chain, names[mapped][0], NAME_CAP);
        if (r < 0) return r;
        r = api->rig_name(ctx, SOURCE_RIG_ID, 1, (uint32_t)pairs[i].source_chain, names[mapped][1], NAME_CAP);
        if (r < 0) return r;
        map[mapped].target_chain = names[mapped][0];
        map[mapped].source_chain = names[mapped][1];
        ++mapped;
    }

    /* The op settings are the derived structs of ages_retarget_defs.h, kept as
     * desc images written by systems/retarget/tests/host_settings.cpp (in metres:
     * this host's space). FK, RunIK and IK take the defaults (null). */
    uint64_t pelvis[sizeof retarget_pelvis_settings_words / sizeof retarget_pelvis_settings_words[0]];
    uint64_t plant[sizeof retarget_plant_settings_words / sizeof retarget_plant_settings_words[0]];
    uint64_t filter[sizeof retarget_filter_settings_words / sizeof retarget_filter_settings_words[0]];
    uint64_t curves[sizeof retarget_curve_settings_words / sizeof retarget_curve_settings_words[0]];

    ages_retarget_op_desc ops[7] = {
        {AGES_RETARGET_OP_PELVIS_MOTION, 1, -1, 0, "Pelvis", desc_image_load(&retarget_pelvis_settings, pelvis)},
        {AGES_RETARGET_OP_FK_CHAINS, 1, -1, 0, "FK", 0},
        {AGES_RETARGET_OP_RUN_IK, 1, -1, 2, "RunIK", 0},
        {AGES_RETARGET_OP_IK_CHAINS, 1, 2, 0, "IK", 0},
        {AGES_RETARGET_OP_SPEED_PLANTING, 1, 2, 0, "Plant", desc_image_load(&retarget_plant_settings, plant)},
        {AGES_RETARGET_OP_FILTER_BONE, 1, -1, 0, "Filter", desc_image_load(&retarget_filter_settings, filter)},
        {AGES_RETARGET_OP_CURVE_REMAP, 1, -1, 0, "Curves", desc_image_load(&retarget_curve_settings, curves)},
    };
    ages_retargeter_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_RETARGETER_DESC_VERSION;
    d.source_rig = SOURCE_RIG_ID;
    d.target_rig = TARGET_RIG_ID;
    d.chain_map = map;
    d.chain_map_count = mapped;
    d.ops = ops;
    d.op_count = 7;
    const ages_writer w = {out, blob_write};
    return api->retargeter_cook(ctx, &d, &w);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    retarget_state* s = (retarget_state*)state;
    const int first = !s->skeletons[0].data;
    ages_result r;
    if (first) {
        /* The target's bone frames are turned a quarter about the up axis. */
        const ages_quat identity = {0, 0, 0, 1};
        r = cook_skeleton(env, source_spec, SOURCE_BONES, identity, &s->skeletons[0]);
        if (r < 0) return r;
        r = cook_skeleton(env, target_spec, TARGET_BONES, axis_angle(env->space->up, PI * 0.5f), &s->skeletons[1]);
        if (r < 0) return r;
    }
    for (int side = 0; side < 2; ++side) {
        const ages_asset_id skeleton = side ? TARGET_SKELETON_ID : SOURCE_SKELETON_ID;
        r = register_blob(target, skeleton, &s->skeletons[side]);
        if (r < 0) return r;
        if (first) {
            r = cook_rig(target, skeleton, &s->rigs[side]);
            if (r < 0) return r;
        }
        r = register_blob(target, side ? TARGET_RIG_ID : SOURCE_RIG_ID, &s->rigs[side]);
        if (r < 0) return r;
    }
    if (first) {
        r = cook_retargeter(target, &s->retargeter);
        if (r < 0) return r;
    }
    return register_blob(target, RETARGETER_ID, &s->retargeter);
}

/* ---- instances -------------------------------------------------------------- */
static ages_result create_instances(ages_cli_env* env, retarget_state* s, int i)
{
    const ages_retarget_api* api = (const ages_retarget_api*)env->system.api;
    const ages_retarget_instance_desc d = {sizeof d, AGES_RETARGET_INSTANCE_DESC_VERSION, RETARGETER_ID, 0, 0,
                                           (uint64_t)i};
    ages_result r = api->retarget_create(env->system.ctx, &d, &s->rt[i]);
    if (r < 0) return r;
    const ages_ik_instance_desc k = {sizeof k, AGES_IK_INSTANCE_DESC_VERSION, TARGET_RIG_ID, (uint64_t)i};
    return api->ik_create(env->system.ctx, &k, &s->ik[i]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    retarget_state* s = (retarget_state*)state;
    const ages_retarget_api* api = (const ages_retarget_api*)env->system.api;
    const char* goals[3] = {"LeftHandIK", "RightHandIK", "RightFootIK"};
    for (int i = 0; i < 3; ++i) {
        const ages_result r =
            api->rig_find(env->system.ctx, TARGET_RIG_ID, 0, ages_name_id(goals[i]), &s->ik_goals[i]);
        if (r < 0) return r;
    }
    for (int i = 0; i < INSTANCES; ++i) {
        const ages_result r = create_instances(env, s, i);
        if (r < 0) return r;
    }
    return AGES_OK;
}

/* ---- the source motion ------------------------------------------------------ */
/* A walk: legs and arms swing about the right axis, the spine twists about up. */
static void walk(const ages_cli_env* env, float phase, ages_transform* model)
{
    ages_transform local[SOURCE_BONES];
    const ages_quat identity = {0, 0, 0, 1};
    const ages_vec3 right = env->space->right, up = env->space->up, forward = env->space->forward;
    reference_pose(env->space, source_spec, SOURCE_BONES, identity, local);
    const float swing = sinf(phase), other = sinf(phase + PI);
    const float cm = 0.01f / env->space->meters_per_unit;
    local[1].pos = add3(local[1].pos, add3(scale3(up, (cosf(phase * 2.0f) - 1.0f) * 2.0f * cm),
                                           scale3(forward, sinf(phase * 0.2f) * 40.0f * cm)));
    local[3].rot = axis_angle(up, 0.15f * swing);
    local[5].rot = axis_angle(right, 0.1f * swing);
    local[8].rot = axis_angle(right, 0.5f * other);
    local[12].rot = axis_angle(right, 0.5f * swing);
    local[9].rot = axis_angle(up, -0.4f - 0.3f * other);
    local[13].rot = axis_angle(up, 0.4f + 0.3f * swing);
    local[15].rot = axis_angle(right, 0.5f * swing);
    local[19].rot = axis_angle(right, 0.5f * other);
    local[16].rot = axis_angle(right, -0.4f * (1.0f - cosf(phase)));
    local[20].rot = axis_angle(right, -0.4f * (1.0f + cosf(phase)));
    for (int i = 0; i < SOURCE_BONES; ++i) {
        const int32_t p = source_spec[i].parent;
        model[i] = local[i];
        if (p < 0) continue;
        model[i].pos = add3(model[p].pos, rotate(model[p].rot, local[i].pos));
        model[i].rot = mul(model[p].rot, local[i].rot);
    }
}

static ages_result frame(ages_cli_env* env, void* state)
{
    retarget_state* s = (retarget_state*)state;
    const ages_retarget_api* api = (const ages_retarget_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    uint32_t source_offsets[INSTANCES], target_offsets[INSTANCES], source_curve_offsets[INSTANCES],
        source_curve_counts[INSTANCES], target_curve_offsets[INSTANCES];
    for (int i = 0; i < INSTANCES; ++i) {
        const float phase = (float)env->frame / 60.0f * (3.0f + 0.1f * (float)i) + 0.7f * (float)i;
        walk(env, phase, &s->source[i * SOURCE_BONES]);
        /* A foot's speed is low while it is planted. */
        s->source_curves[i * 2].name_id = ages_name_id("speed_l");
        s->source_curves[i * 2].value = fabsf(sinf(phase * 0.5f)) * 60.0f * 0.01f / env->space->meters_per_unit;
        s->source_curves[i * 2 + 1].name_id = ages_name_id("speed_r");
        s->source_curves[i * 2 + 1].value = fabsf(cosf(phase * 0.5f)) * 60.0f * 0.01f / env->space->meters_per_unit;
        source_offsets[i] = (uint32_t)i * SOURCE_BONES;
        target_offsets[i] = (uint32_t)i * TARGET_BONES;
        source_curve_offsets[i] = (uint32_t)i * 2;
        source_curve_counts[i] = 2;
        target_curve_offsets[i] = (uint32_t)i * CURVE_CAP;
    }

    if (env->frame % 29 == 28) { /* runtime overrides are part of the swapped state */
        const uint32_t i = env->frame % INSTANCES;
        const uint32_t phase = env->frame / 29 % 2;
        const ages_result r = api->retarget_set_param(ctx, s->rt[i], 4, AGES_RETARGET_PARAM_OP_ENABLED,
                                                      phase ? 1.0f : 0.0f);
        if (r < 0) return r;
    }

    ages_retarget_frame f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.version = AGES_RETARGET_FRAME_VERSION;
    f.dt = 1.0f / 60.0f;
    f.instances = s->rt;
    f.instance_count = INSTANCES;
    f.source_poses = s->source;
    f.source_offsets = source_offsets;
    f.source_curves = s->source_curves;
    f.source_curve_offsets = source_curve_offsets;
    f.source_curve_counts = source_curve_counts;
    f.target_poses = s->target;
    f.target_offsets = target_offsets;
    f.target_curves = s->target_curves;
    f.target_curve_offsets = target_curve_offsets;
    f.target_curve_counts = s->target_curve_counts;
    f.max_target_curves = CURVE_CAP;
    for (uint32_t begin = 0; begin < INSTANCES; begin += 7)
        api->retarget_run_range(ctx, &f, begin, begin + 7 < INSTANCES ? begin + 7 : INSTANCES, 0);
    ages_cli_trace(env, s->target, sizeof s->target);
    ages_cli_trace(env, s->target_curve_counts, sizeof s->target_curve_counts);
    ages_cli_trace(env, s->target_curves, sizeof s->target_curves);

    /* The IK instances reach from the retargeted poses. */
    ages_ik_goal goals[INSTANCES * 3];
    uint32_t goal_offsets[INSTANCES], goal_counts[INSTANCES];
    memset(goals, 0, sizeof goals);
    for (int i = 0; i < INSTANCES; ++i) {
        const float a = (float)env->frame * 0.05f + (float)i;
        goal_offsets[i] = (uint32_t)i * 3;
        goal_counts[i] = 3;
        for (int g = 0; g < 3; ++g) {
            ages_ik_goal* goal = &goals[i * 3 + g];
            goal->goal = (uint32_t)s->ik_goals[g];
            goal->enabled = 1;
            goal->position_space = AGES_IK_SPACE_ADDITIVE;
            goal->rotation_space = AGES_IK_SPACE_ADDITIVE;
            goal->position_alpha = 1.0f;
            goal->position = place(env->space, 12.0f * cosf(a + (float)g), g == 2 ? 15.0f : 10.0f * sinf(a),
                                   g == 2 ? 5.0f * sinf(a) : 20.0f);
            goal->rotation.w = 1.0f;
        }
    }
    ages_ik_frame k;
    memset(&k, 0, sizeof k);
    k.size = sizeof k;
    k.version = AGES_IK_FRAME_VERSION;
    k.instances = s->ik;
    k.instance_count = INSTANCES;
    k.poses = s->target;
    k.pose_offsets = target_offsets;
    k.goals = goals;
    k.goal_offsets = goal_offsets;
    k.goal_counts = goal_counts;
    for (uint32_t begin = 0; begin < INSTANCES; begin += 11)
        api->ik_solve_range(ctx, &k, begin, begin + 11 < INSTANCES ? begin + 11 : INSTANCES, 0);
    ages_cli_trace(env, s->target, sizeof s->target);
    for (int i = 0; i < INSTANCES * TARGET_BONES; ++i) {
        const ages_transform* t = &s->target[i]; /* a broken pose would match across swaps too */
        if (!isfinite(t->pos.x + t->pos.y + t->pos.z + t->rot.x + t->rot.y + t->rot.z + t->rot.w))
            return AGES_ERR_INTERNAL;
    }

    if (env->frame % 41 == 40) { /* handle reuse crosses swaps */
        const int i = (int)(env->frame / 41 * 5 % INSTANCES);
        ages_result r = api->retarget_destroy(ctx, s->rt[i]);
        if (r < 0) return r;
        r = api->ik_destroy(ctx, s->ik[i]);
        if (r < 0) return r;
        r = create_instances(env, s, i);
        if (r < 0) return r;
        ages_cli_trace(env, &s->rt[i], sizeof s->rt[i]);
        ages_cli_trace(env, &s->ik[i], sizeof s->ik[i]);
    }
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    retarget_state* s = (retarget_state*)state;
    (void)env;
    for (int i = 0; i < 2; ++i) {
        free(s->skeletons[i].data);
        free(s->rigs[i].data);
    }
    free(s->retargeter.data);
}

static const char* const companions[] = {"anim", 0};

const ages_cli_scenario ages_cli_scenario_retarget = {
    "retarget", companions, sizeof(retarget_state), assets, setup, frame, teardown,
};
