// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Motion-matching characters. The selection rules, query building and blend
// stack are ports in ../epic; this file owns the instances, samples poses and
// the character's history, and moves data across the ABI.
#include "mm_character.hpp"

#include <string.h>

#include "../epic/mm/mirror.hpp"
#include "../epic/mm/search.hpp"
#include "mathx.hpp"
#include "mm_assets.hpp"
#include "settings.hpp"

namespace ages {
namespace motion {

using anim::Transform;
using mm::DatabaseRuntime;

namespace {

constexpr float kForever = 1.0e30f;
constexpr uint32_t kMaxClipCurves = AGES_ANIM_MAX_CURVES;

float finite_or(float f, float fallback) { return f - f == 0.0f ? f : fallback; }

bool finite_transform(const ages_transform& t)
{
    const float sum = mathx::quat_dot(t.rot, t.rot) + dmath::length_sq(t.pos) + dmath::length_sq(t.scale);
    return sum - sum == 0.0f;
}

void clear_state(MmState& s)
{
    memset(&s, 0, sizeof(s));
    s.search_age = kForever;
    s.wanted_rate = 1.0f;
}

// ---- samplers for the query -------------------------------------------------

bool usable(const ages_trajectory_sample& s)
{
    const float sum = s.time + mathx::quat_dot(s.facing, s.facing) + dmath::length_sq(s.position);
    return sum - sum == 0.0f;
}

// The host's trajectory; "now" is the character's own transform. Samples that
// are not finite are ignored.
struct TrajectorySource {
    const ages_trajectory_sample* samples;
    uint32_t count;
    Transform world;

    Transform at(float t) const
    {
        // The nearest samples on both sides of t; (0, world) is one of them.
        float lo_t = -kForever, hi_t = kForever;
        Transform lo, hi;
        auto offer = [&](float time, const Transform& value) {
            if (time <= t && time >= lo_t) lo_t = time, lo = value;
            if (time >= t && time <= hi_t) hi_t = time, hi = value;
        };
        offer(0.0f, world);
        for (uint32_t i = 0; i < count; ++i) {
            const ages_trajectory_sample& s = samples[i];
            if (s.time == 0.0f || !usable(s)) continue;
            offer(s.time, Transform(s.facing, s.position));
        }
        if (lo_t > -kForever && hi_t < kForever)
            return hi_t > lo_t ? anim::transform_blend(lo, hi, (t - lo_t) / (hi_t - lo_t)) : lo;
        // Past an end: carry on with the velocity of the last interval.
        const bool below = lo_t <= -kForever;
        const float end_t = below ? hi_t : lo_t;
        const Transform end = below ? hi : lo;
        float other_t = end_t;
        Transform other = end;
        float best = kForever;
        auto consider = [&](float time, const Transform& value) {
            const float gap = below ? time - end_t : end_t - time;
            if (gap > 1.0e-4f && gap < best) best = gap, other_t = time, other = value;
        };
        consider(0.0f, world);
        for (uint32_t i = 0; i < count; ++i)
            if (usable(samples[i]))
                consider(samples[i].time, Transform(samples[i].facing, samples[i].position));
        if (other_t == end_t) return end;
        Transform out = end;
        out.t = dmath::lerp(end.t, other.t, (t - end_t) / (other_t - end_t));
        return out;
    }
};

Transform trajectory_bone(void* user, float time, int32_t)
{
    return static_cast<const TrajectorySource*>(user)->at(time);
}
float no_curve(void*, float, uint32_t) { return 0.0f; }
void no_phase(void*, float, int32_t, float* out2) { out2[0] = out2[1] = 0.0f; }
float no_distance(void*, float, uint32_t) { return 0.0f; }

// The character's own last outputs; "now" is the newest of them.
struct PoseSource {
    const MmCharacter& c;
    Transform world;

    uint32_t slot(uint32_t back) const { return (c.state.history_newest + kPoseHistory - back) % kPoseHistory; }

    // The reference pose stands in before the first frame.
    Transform rest(int32_t bone) const
    {
        return bone < 0 ? world : Transform::from(c.view.ref_model[bone]) * world;
    }
    Transform entry(uint32_t at, int32_t bone) const
    {
        const Transform root = Transform::from(c.history_world[at]);
        if (bone < 0) return root;
        return Transform::from(c.history_model[uint64_t(at) * c.view.bone_count + uint32_t(bone)]) * root;
    }
    Transform at(float t, int32_t bone) const
    {
        const uint32_t n = c.state.history_count;
        if (n == 0) return rest(bone);
        const float age = t < 0.0f ? -t : 0.0f;
        uint32_t newer = slot(0);
        for (uint32_t back = 1; back < n; ++back) {
            const uint32_t older = slot(back);
            const float a = c.history_age[newer], b = c.history_age[older];
            if (age <= b) {
                const float w = b > a ? mathx::clampf((age - a) / (b - a), 0.0f, 1.0f) : 0.0f;
                return anim::transform_blend(entry(newer, bone), entry(older, bone), w);
            }
            newer = older;
        }
        return entry(newer, bone);
    }
};

Transform pose_bone(void* user, float time, int32_t bone)
{
    return static_cast<const PoseSource*>(user)->at(time, bone);
}
float pose_curve(void* user, float, uint32_t name_id)
{
    const MmCharacter& c = static_cast<const PoseSource*>(user)->c;
    for (uint32_t i = 0; i < c.settings.curve_count; ++i)
        if (c.curve_name_ids[i] == name_id) return c.curves[i];
    return 0.0f;
}

// ---- playing clips ----------------------------------------------------------

struct Playing {
    const DatabaseRuntime* rt;
    const anim::ClipView* clip;
    const mm::Range* range;
};

// False if a player refers to something that is not there (stale state).
bool resolve(const DatabaseRuntime* const* runtimes, uint32_t count, const blend::Player& p, Playing* out)
{
    if (p.database >= count || !runtimes[p.database]) return false;
    const DatabaseRuntime* rt = runtimes[p.database];
    if (p.entry >= rt->db.head->entry_count || p.range >= rt->db.head->range_count ||
        rt->db.ranges[p.range].entry != p.entry || rt->db.ranges[p.range].mirrored != p.mirrored ||
        rt->db.ranges[p.range].looping != p.looping)
        return false;
    *out = Playing{rt, &rt->clips[p.entry], &rt->db.ranges[p.range]};
    return true;
}

mm::Mirror mirror_of(const DatabaseRuntime& rt, const anim::SkeletonView& skeleton)
{
    return mm::Mirror{rt.schema.head->mirror_normal, rt.schema.mirror, skeleton.parents, rt.schema.ref_rotations,
                      skeleton.bone_count};
}

// Pose, curves (by the character's layout) and root motion of one player over
// its last step.
void sample_player(const MmCharacter& c, const Playing& at, const blend::Player& p, float t0, int32_t loops,
                   ages_transform* pose, float* clip_curves, float* curves, Transform* root)
{
    const anim::ClipView& clip = *at.clip;
    clip.sample(p.time, false, pose, clip.curve_count ? clip_curves : nullptr);
    *root = clip.root_motion(t0, p.time, loops);
    if (p.mirrored) {
        const mm::Mirror m = mirror_of(*at.rt, c.view);
        mm::mirror_pose(m, pose);
        *root = mm::mirror_root(m, *root);
    }
    for (uint32_t i = 0; i < c.settings.curve_count; ++i) {
        curves[i] = 0.0f;
        for (uint32_t k = 0; k < clip.curve_count; ++k)
            if (clip.curve_name_ids[k] == c.curve_name_ids[i]) {
                curves[i] = clip_curves[k];
                break;
            }
    }
}

// Where a player was and how often it wrapped during the step that ended now.
struct Step {
    float t0;
    int32_t loops;
};

Step advance(blend::Player& p, const anim::ClipView& clip, float dt)
{
    Step step = {p.time, 0};
    const float length = clip.duration;
    float t = p.time + dt * p.play_rate;
    if (p.looping && length > 0.0f) {
        float loops = __builtin_floorf(t / length);
        loops = mathx::clampf(loops, -1024.0f, 1024.0f);
        t = mathx::clampf(t - loops * length, 0.0f, length);
        step.loops = int32_t(loops);
    } else {
        t = mathx::clampf(t, 0.0f, length);
    }
    p.time = t;
    p.elapsed += dt;
    return step;
}

// ---- one character ------------------------------------------------------------

// What one character's update takes from the worker's scratch arena.
struct Needs {
    uint64_t dims = 1, projected = 1, neighbors = 1, bones = 0, curves = 1;

    uint64_t bytes() const
    {
        // Eight allocations, each rounded up to 16 bytes.
        return 2 * dims * sizeof(float) + projected * sizeof(float) + neighbors * sizeof(Neighbor) +
               2 * bones * sizeof(ages_transform) + (kMaxClipCurves + 2 * curves) * sizeof(float) + 9 * 16;
    }
};

Needs needs_of(const MmCharacter& c, const DatabaseRuntime* const* runtimes, uint32_t count)
{
    Needs n;
    n.bones = c.view.bone_count;
    n.curves = uint64_t(c.settings.curve_count) + 1;
    for (uint32_t i = 0; i < count; ++i) {
        const mm::DatabaseHead& h = *runtimes[i]->db.head;
        const uint64_t projected = uint64_t(h.pca_components) + h.dims;
        if (h.dims > n.dims) n.dims = h.dims;
        if (projected > n.projected) n.projected = projected;
        if (h.query_neighbors > n.neighbors) n.neighbors = h.query_neighbors;
    }
    return n;
}

struct Scratchpad {
    float* query;
    float* continuing;
    float* projected;
    Neighbor* neighbors;
    ages_transform* sample;
    ages_transform* output;
    float* clip_curves;
    float* player_curves;
    float* curves;
};

struct Found {
    uint32_t database;
    int32_t pose;
    float cost;
};

// The feature vector of the playing pose, between two poses if a channel wants
// the interpolated one.
void continuing_values(const DatabaseRuntime& rt, const mm::Range& range, int32_t pose, float time, float* out)
{
    const uint32_t dims = rt.db.head->dims;
    memcpy(out, rt.db.values + uint64_t(pose) * dims, size_t(dims) * sizeof(float));
    if (!rt.interpolates) return;
    const float exact = time * rt.schema.head->sample_rate - float(range.first_sample);
    const float rel = float(uint32_t(pose) - range.first_pose);
    const int32_t side = exact >= rel ? 1 : -1;
    const int64_t other = int64_t(pose) + side;
    if (other < range.first_pose || other >= int64_t(range.first_pose) + range.pose_count) return;
    const float w = mathx::clampf(mathx::absf(exact - rel), 0.0f, 1.0f);
    for (uint32_t i = 0; i < rt.schema.head->channel_count; ++i) {
        const mm::Channel& c = rt.schema.channels[i];
        if (c.input_query_pose != AGES_MM_QUERY_CONTINUING_INTERP) continue;
        for (uint32_t d = c.data_offset; d < c.data_offset + c.cardinality; ++d)
            out[d] = mathx::lerpf(out[d], rt.db.values[uint64_t(other) * dims + d], w);
    }
}

void note_candidates(MmCharacter& c, const DatabaseRuntime& rt, const float* query, const mm::CandidateList& list)
{
    for (uint32_t i = 0; i < list.size; ++i) {
        const uint32_t pose = list.items[i].pose;
        const float cost = list.items[i].cost;
        uint32_t at = c.candidate_count;
        while (at && cost < c.candidates[at - 1].cost) --at;
        if (at >= kCandidates) continue;
        if (c.candidate_count < kCandidates) ++c.candidate_count;
        for (uint32_t k = c.candidate_count - 1; k > at; --k) c.candidates[k] = c.candidates[k - 1];
        const mm::Range& range = rt.db.ranges[rt.db.meta[pose].range];
        ages_mm_candidate& out = c.candidates[at];
        out = ages_mm_candidate{};
        out.clip = rt.db.entries[range.entry].clip;
        out.pose_index = int32_t(pose);
        out.flags = range.mirrored ? AGES_MM_RESULT_MIRRORED : 0u;
        out.time = float(range.first_sample + int32_t(pose - range.first_pose)) / rt.schema.head->sample_rate;
        out.cost = cost;
        const float* values = rt.db.values + uint64_t(pose) * rt.db.head->dims;
        for (uint32_t k = 0; k < rt.schema.head->channel_count; ++k) {
            const mm::Channel& ch = rt.schema.channels[k];
            if (ch.top_channel >= AGES_MM_DEBUG_CHANNELS) continue;
            for (uint32_t d = ch.data_offset; d < ch.data_offset + ch.cardinality; ++d) {
                const float x = (values[d] - query[d]) * rt.db.weights_sqrt[d];
                out.channel_cost[ch.top_channel] += x * x;
            }
        }
    }
}

struct Update {
    ages_plugin_ctx& ctx;
    const ages_mm_frame& frame;
    MmCharacter& c;
    const ages_mm_input& in;
    Scratchpad s;
    const DatabaseRuntime* runtimes[kMaxDatabases];
    float dt;

    // Searches all databases. `current` is the playing pose, or null.
    Found search(const Playing* current, int32_t current_pose, uint32_t current_database, const Transform& world,
                 bool bias_continuing, const float** query_of_found)
    {
        MmState& st = c.state;
        const uint32_t samples = in.trajectory ? (in.trajectory_count < 256u ? in.trajectory_count : 256u) : 0u;
        TrajectorySource trajectory = {in.trajectory, samples, world};
        PoseSource pose = {c, world};
        const mm::FeatureSampler trajectory_sampler = {&trajectory, trajectory_bone, no_curve, no_phase,
                                                       no_distance};
        const mm::FeatureSampler pose_sampler = {&pose, pose_bone, pose_curve, no_phase, no_distance};

        if (current)
            continuing_values(*current->rt, *current->range, current_pose,
                              st.stack.players[0].time, s.continuing);
        uint64_t built = 0;  // schema of the query in s.query
        auto query_for = [&](const DatabaseRuntime& rt) {
            if (built == rt.schema.content_hash) return;
            const bool continuing = current && current->rt->schema.content_hash == rt.schema.content_hash;
            mm::build_query(rt.schema, ctx.space, continuing ? s.continuing : nullptr, trajectory_sampler,
                            pose_sampler, s.query);
            built = rt.schema.content_hash;
        };

        Found found = {0, -1, 0.0f};
        mm::SearchBest best;
        if (current && bias_continuing) {
            query_for(*current->rt);
            best.pose = current_pose;
            best.cost = mm::pose_cost(current->rt->db, s.query, uint32_t(current_pose)) +
                        current->rt->db.head->continuing_pose_cost_bias;
            if (!(best.cost == best.cost)) best.cost = kForever;
            found = Found{current_database, current_pose, best.cost};
        }
        c.candidate_count = 0;
        for (uint32_t i = 0; i < c.database_count; ++i) {
            const DatabaseRuntime* rt = runtimes[i];
            if (!rt) continue;
            query_for(*rt);
            mm::Selectability rules = {};
            rules.db = &rt->db;
            rules.database = i;
            rules.history = &st.picked;
            rules.continuing_pose = current && current_database == i ? current_pose : -1;
            rules.sample_rate = rt->schema.head->sample_rate;
            rules.jump_min = c.settings.jump_min;
            rules.jump_max = c.settings.jump_max;
            rules.tag = in.tag_filter;

            mm::SearchCandidate items[kCandidates];
            mm::CandidateList list = {items, kCandidates, 0};
            mm::SearchRequest request = {};
            request.db = &rt->db;
            request.channels = rt->schema.channels;
            request.channel_count = rt->schema.head->channel_count;
            request.query = s.query;
            request.filter = mm::SearchFilter{mm::pose_excluded, &rules};
            request.neighbors = s.neighbors;
            request.projected = s.projected;
            request.candidates = &list;
            if (mm::search_database(request, &best)) found = Found{i, best.pose, best.cost};
            note_candidates(c, *rt, s.query, list);
        }
        if (found.pose >= 0) query_for(*runtimes[found.database]);
        *query_of_found = s.query;
        return found;
    }
};

blend::Player player_for(const DatabaseRuntime& rt, uint32_t database, int32_t pose, float blend_time)
{
    const uint32_t range_index = rt.db.meta[pose].range;
    const mm::Range& range = rt.db.ranges[range_index];
    blend::Player p = {};
    p.database = database;
    p.entry = range.entry;
    p.range = range_index;
    p.mirrored = range.mirrored;
    p.looping = range.looping;
    p.time = mathx::minf(float(range.first_sample + int32_t(uint32_t(pose) - range.first_pose)) /
                             rt.schema.head->sample_rate,
                         rt.clips[range.entry].duration);
    p.play_rate = 1.0f;
    p.blend_time = blend_time;
    return p;
}

// The pose of `range` nearest to a clip time, or -1 when the time has left it.
int32_t pose_at(const mm::Range& range, float time, float sample_rate)
{
    int32_t rel = int32_t(__builtin_floorf(time * sample_rate + 0.5f)) - range.first_sample;
    if (range.looping && range.pose_count) {
        rel %= int32_t(range.pose_count);
        if (rel < 0) rel += int32_t(range.pose_count);
    }
    if (rel < 0 || uint32_t(rel) >= range.pose_count) return -1;
    return int32_t(range.first_pose) + rel;
}

void update_character(Update& u, uint32_t index)
{
    MmCharacter& c = u.c;
    MmState& st = c.state;
    const ages_mm_frame& f = u.frame;
    const ages_mm_input& in = u.in;
    const uint32_t bones = c.view.bone_count;
    const float dt = u.dt;

    ages_transform world = in.world_from_model;
    if (!finite_transform(world)) world = mathx::transform_identity();
    if (in.flags & AGES_MM_INPUT_RESET) {
        clear_state(st);
        c.candidate_count = 0;
    }
    for (uint32_t i = 0; i < kMaxDatabases; ++i)
        u.runtimes[i] = i < c.database_count ? mm::database_runtime(u.ctx, c.databases[i]) : nullptr;

    // Drop players whose data is gone.
    Playing playing = {};
    if (st.stack.count > blend::kMaxPlayers) st.stack.count = 0;
    for (uint32_t i = 0; i < st.stack.count; ++i)
        if (!resolve(u.runtimes, c.database_count, st.stack.players[i], &playing)) {
            st.stack.count = i;
            break;
        }

    const bool has_current = st.stack.count && resolve(u.runtimes, c.database_count, st.stack.players[0], &playing);
    const Playing current = playing;
    int32_t current_pose = -1;
    uint32_t current_database = 0;
    if (has_current) {
        current_pose = pose_at(*current.range, st.stack.players[0].time, current.rt->schema.head->sample_rate);
        current_database = st.stack.players[0].database;
    }
    const bool can_advance = current_pose >= 0;

    const bool wants = !can_advance || st.search_age >= c.settings.throttle || (in.flags & AGES_MM_INPUT_FORCE_SEARCH);
    const bool searching = wants && !(in.flags & AGES_MM_INPUT_NO_SEARCH);
    int32_t selected = current_pose;
    uint32_t selected_database = current_database;
    bool switched = false;
    bool jumped_inertially = false;
    const float* query = nullptr;
    if (searching) {
        st.search_age = 0.0f;
        const Found found = u.search(can_advance ? &current : nullptr, current_pose, current_database,
                                     Transform::from(world), !(in.flags & AGES_MM_INPUT_INTERRUPT), &query);
        if (found.pose >= 0) {
            st.cost = found.cost;
            selected = found.pose;
            selected_database = found.database;
            if (!can_advance || found.database != current_database || found.pose != current_pose) {
                const DatabaseRuntime& rt = *u.runtimes[found.database];
                blend::Player next = player_for(rt, found.database, found.pose, c.settings.blend_time);
                next.play_rate = st.wanted_rate;
                float left = -1.0f;
                if (st.stack.count && !st.stack.players[0].looping && has_current)
                    left = mathx::maxf(0.0f, current.clip->duration - st.stack.players[0].time);
                if (c.inertial) {
                    jumped_inertially = st.stack.count != 0;
                    st.stack.count = 0;
                }
                blend::push(st.stack, next, left, c.settings.max_active_blends);
                switched = true;
            }
        }
    } else {
        st.search_age = mathx::minf(st.search_age + dt, kForever);
    }

    // Play rate: from the speed wanted over the speed of the picked pose.
    if (!(c.settings.play_rate_max > c.settings.play_rate_min)) {
        st.wanted_rate = c.settings.play_rate_min;
    } else if (query && selected >= 0) {
        const DatabaseRuntime& rt = *u.runtimes[selected_database];
        const float ratio = mm::estimated_speed_ratio(
            rt.schema, query, rt.db.values + uint64_t(selected) * rt.db.head->dims);
        st.wanted_rate = mathx::clampf(finite_or(ratio, 1.0f), c.settings.play_rate_min, c.settings.play_rate_max);
    }
    float multiplier = finite_or(in.play_rate_multiplier, 1.0f);
    if (!(multiplier > 0.0f)) multiplier = 1.0f;
    if (st.stack.count) st.stack.players[0].play_rate = st.wanted_rate * mathx::minf(multiplier, 100.0f);
    if (selected >= 0)
        st.picked.update(selected_database, selected, dt, c.settings.reselect_history);

    // Advance every player, then drop the ones hidden under a finished blend.
    Step steps[blend::kMaxPlayers];
    Playing players[blend::kMaxPlayers];
    for (uint32_t i = 0; i < st.stack.count; ++i) {
        resolve(u.runtimes, c.database_count, st.stack.players[i], &players[i]);
        steps[i] = advance(st.stack.players[i], *players[i].clip, dt);
    }
    blend::prune(st.stack, c.settings.max_active_blends, c.settings.ease);

    // Blend from the oldest player up.
    ages_transform* out = u.s.output;
    Transform root;
    if (st.stack.count == 0) {
        for (uint32_t b = 0; b < bones; ++b) out[b] = c.view.ref_local[b];
        for (uint32_t i = 0; i < c.settings.curve_count; ++i) u.s.curves[i] = 0.0f;
    }
    for (uint32_t i = st.stack.count; i-- > 0;) {
        const blend::Player& p = st.stack.players[i];
        const bool base = i + 1 == st.stack.count;
        Transform step_root;
        sample_player(c, players[i], p, steps[i].t0, steps[i].loops, base ? out : u.s.sample, u.s.clip_curves,
                      base ? u.s.curves : u.s.player_curves, &step_root);
        if (base) {
            root = step_root;
            continue;
        }
        const float w = blend::blend_in_weight(p, c.settings.ease);
        for (uint32_t b = 0; b < bones; ++b)
            out[b] = anim::transform_blend(Transform::from(out[b]), Transform::from(u.s.sample[b]), w).to_ages();
        root = anim::transform_blend(root, step_root, w);
        for (uint32_t k = 0; k < c.settings.curve_count; ++k)
            u.s.curves[k] = mathx::lerpf(u.s.curves[k], u.s.player_curves[k], w);
    }
    if (c.inertial) {
        Inertializer& blender = *c.inertial;
        if (jumped_inertially)
            inertial::request(blender.config, blender.state, blender.buffers, c.settings.blend_time,
                              inertial::kSpaceLocal, c.settings.ease, nullptr);
        inertial::evaluate(blender.config, blender.state, blender.buffers, dt,
                           (in.flags & AGES_MM_INPUT_RESET) != 0, out, u.s.curves, world);
    }

    // Outputs.
    memcpy(f.poses + f.pose_offsets[index], out, size_t(bones) * sizeof(ages_transform));
    if (f.root_motion) f.root_motion[index] = root.to_ages();
    for (uint32_t i = 0; i < c.settings.curve_count; ++i) c.curves[i] = u.s.curves[i];
    if (f.curves && f.curve_offsets && c.settings.curve_count)
        memcpy(f.curves + f.curve_offsets[index], u.s.curves, size_t(c.settings.curve_count) * sizeof(float));

    const blend::Player* top = st.stack.count ? &st.stack.players[0] : nullptr;
    if (f.results) {
        ages_mm_result r = {};
        if (top) {
            r.database = c.databases[top->database];
            r.clip = players[0].rt->db.entries[top->entry].clip;
            r.pose_index = pose_at(*players[0].range, top->time, players[0].rt->schema.head->sample_rate);
            if (r.pose_index < 0) r.pose_index = selected;
            r.flags = top->mirrored ? AGES_MM_RESULT_MIRRORED : 0u;
            r.time = top->time;
            r.play_rate = top->play_rate;
        } else {
            r.pose_index = -1;
        }
        if (searching) r.flags |= AGES_MM_RESULT_SEARCHED;
        if (switched) r.flags |= AGES_MM_RESULT_SWITCHED;
        r.cost = st.cost;
        f.results[index] = r;
    }
    if (f.event_counts) {
        uint32_t written = 0;
        if (top && f.events && f.max_events) {
            anim::ClipEventHit hits[16];
            const anim::ClipView& clip = *players[0].clip;
            const uint32_t total =
                clip.events_between(steps[0].t0, top->time, steps[0].loops, switched, hits, 16);
            ages_anim_event* events = f.events + uint64_t(index) * f.max_events;
            for (uint32_t i = 0; i < total && i < 16 && written < f.max_events; ++i) {
                const ages_clip_event& e = clip.events[hits[i].event];
                ages_anim_event ev = {};
                ev.user_data = c.user_data;
                ev.clip = players[0].rt->db.entries[top->entry].clip;
                ev.name_id = e.name_id;
                ev.kind = e.kind;
                ev.phase = hits[i].phase;
                ev.time = hits[i].time;
                ev.weight = blend::blend_in_weight(*top, c.settings.ease);
                events[written++] = ev;
            }
        }
        f.event_counts[index] = written;
    }

    // Remember this output for the next query.
    st.history_newest = (st.history_newest + 1) % kPoseHistory;
    if (st.history_count < kPoseHistory) ++st.history_count;
    for (uint32_t back = 1; back < st.history_count; ++back)
        c.history_age[(st.history_newest + kPoseHistory - back) % kPoseHistory] += dt;
    c.history_age[st.history_newest] = 0.0f;
    c.history_world[st.history_newest] = world;
    ages_transform* model = c.history_model + uint64_t(st.history_newest) * bones;
    for (uint32_t b = 0; b < bones; ++b) {
        const int32_t p = c.view.parents[b];
        model[b] = p < 0 ? out[b] : (Transform::from(out[b]) * Transform::from(model[p])).to_ages();
    }
}

// ---- instances ----------------------------------------------------------------

// Checks a database list for the character's skeleton; fills `runtimes`.
ages_result check_databases(const ages_plugin_ctx& ctx, uint64_t skeleton_hash, const ages_asset_id* ids,
                            uint32_t count, const DatabaseRuntime** runtimes)
{
    if (!ids || count == 0 || count > kMaxDatabases) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        runtimes[i] = mm::database_runtime(ctx, ids[i]);
        if (!runtimes[i]) return AGES_ERR_NOT_FOUND;
        if (runtimes[i]->db.head->skeleton_hash != skeleton_hash) return AGES_ERR_INVALID_ARG;
    }
    return AGES_OK;
}

ages_result take_databases(ages_plugin_ctx& ctx, MmCharacter& c, const ages_asset_id* ids, uint32_t count)
{
    const DatabaseRuntime* runtimes[kMaxDatabases] = {};
    const ages_result r = check_databases(ctx, c.view.content_hash, ids, count, runtimes);
    if (r != AGES_OK) return r;
    if (!ctx.scratch.reserve_bytes(needs_of(c, runtimes, count).bytes())) return AGES_ERR_OUT_OF_MEMORY;
    // Reference the new list before the old one goes.
    ages_asset_id kept[kMaxDatabases];
    for (uint32_t i = 0; i < count; ++i) {
        kept[i] = ids[i];
        ctx.registry.add_ref(ids[i]);
    }
    if (c.holds_databases)
        for (uint32_t i = 0; i < c.database_count; ++i) ctx.registry.release(c.databases[i]);
    memcpy(c.databases, kept, size_t(count) * sizeof(ages_asset_id));
    c.database_count = count;
    c.holds_databases = true;
    return AGES_OK;
}

bool settings_valid(const MmSettings& s)
{
    return s.blend_time >= 0.0f && s.blend_time <= 60.0f && s.max_active_blends >= 1 &&
           s.max_active_blends <= blend::kMaxActiveBlends && s.ease >= AGES_EASE_LINEAR &&
           s.ease <= AGES_EASE_EXP_IN_OUT && s.jump_min == s.jump_min && s.jump_max == s.jump_max &&
           mathx::absf(s.jump_min) <= 60.0f && mathx::absf(s.jump_max) <= 60.0f && s.reselect_history >= 0.0f &&
           s.throttle >= 0.0f && s.play_rate_min > 0.0f && s.play_rate_max >= s.play_rate_min &&
           s.play_rate_max <= 100.0f && s.curve_count <= AGES_ANIM_MAX_CURVES;
}

// Skeleton reference and the instance's block.
ages_result setup(ages_plugin_ctx& ctx, MmCharacter& c, ages_asset_id skeleton)
{
    if (!ctx.registry.skeleton(skeleton, &c.view)) return AGES_ERR_NOT_FOUND;
    c.skeleton = skeleton;
    ctx.registry.add_ref(skeleton);
    c.holds_skeleton = true;
    const uint64_t bones = c.view.bone_count, curves = c.settings.curve_count;
    const uint64_t world = kPoseHistory * sizeof(ages_transform);
    const uint64_t model = kPoseHistory * bones * sizeof(ages_transform);
    const uint64_t total = world + model + kPoseHistory * sizeof(float) + curves * (sizeof(uint32_t) + sizeof(float));
    c.memory = static_cast<uint8_t*>(ctx.host.alloc_bytes(total, 16, AGES_MEM_STATE));
    if (!c.memory) return AGES_ERR_OUT_OF_MEMORY;
    memset(c.memory, 0, size_t(total));
    uint8_t* at = c.memory;
    c.history_world = reinterpret_cast<ages_transform*>(at);
    at += world;
    c.history_model = reinterpret_cast<ages_transform*>(at);
    at += model;
    c.history_age = reinterpret_cast<float*>(at);
    at += kPoseHistory * sizeof(float);
    c.curve_name_ids = reinterpret_cast<uint32_t*>(at);
    at += curves * sizeof(uint32_t);
    c.curves = reinterpret_cast<float*>(at);
    return AGES_OK;
}

}  // namespace

void MmCharacter::release(ages_plugin_ctx& ctx)
{
    if (inertial) {
        inertial->release(ctx);
        ctx.host.destroy(inertial);
        inertial = nullptr;
    }
    if (memory) ctx.host.free(memory);
    memory = nullptr;
    if (holds_databases)
        for (uint32_t i = 0; i < database_count; ++i) ctx.registry.release(databases[i]);
    holds_databases = false;
    if (holds_skeleton) ctx.registry.release(skeleton);
    holds_skeleton = false;
}

ages_result AGES_CALL mm_create(ages_plugin_ctx* ctx, const ages_mm_character_desc* desc, ages_mm_character* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc) || desc->version != AGES_MM_CHARACTER_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->curve_count && !desc->curve_name_ids) return AGES_ERR_INVALID_ARG;

    ages_mm_character_settings in;
    const ages_result read = read_settings(ctx->space, desc->settings, AGES_MM_CHARACTER_SETTINGS_VERSION, &in);
    if (read != AGES_OK) return read;
    MmSettings s = {};
    s.blend_time = in.blend_time;
    s.max_active_blends = in.max_active_blends ? in.max_active_blends : 4u;
    s.ease = in.ease;
    s.jump_min = in.pose_jump_threshold_min;
    s.jump_max = in.pose_jump_threshold_max;
    s.reselect_history = in.pose_reselect_history;
    s.throttle = in.search_throttle_time;
    s.play_rate_min = in.play_rate_min == 0.0f ? 1.0f : in.play_rate_min;
    s.play_rate_max = in.play_rate_max == 0.0f ? 1.0f : in.play_rate_max;
    s.flags = in.flags;
    s.curve_count = desc->curve_count;
    if (!settings_valid(s)) return AGES_ERR_INVALID_ARG;

    MmCharacter* c = ctx->host.create<MmCharacter>();
    if (!c) return AGES_ERR_OUT_OF_MEMORY;
    c->settings = s;
    c->user_data = desc->user_data;
    clear_state(c->state);
    ages_result r = setup(*ctx, *c, desc->skeleton);
    if (r == AGES_OK) {
        for (uint32_t i = 0; i < s.curve_count; ++i) c->curve_name_ids[i] = desc->curve_name_ids[i];
        r = take_databases(*ctx, *c, desc->databases, desc->database_count);
    }
    if (r == AGES_OK && (s.flags & AGES_MM_CHAR_INERTIAL_BLEND)) {
        ages_inertializer_settings blend;
        default_settings(ctx->space, &blend);
        blend.default_duration = s.blend_time;
        blend.default_ease = s.ease;
        ages_inertializer_desc inertial = {};
        inertial.size = sizeof inertial;
        inertial.version = AGES_INERTIALIZER_DESC_VERSION;
        inertial.skeleton = desc->skeleton;
        inertial.settings = &blend;
        inertial.curve_count = s.curve_count;
        inertial.curve_name_ids = c->curve_name_ids;
        r = inertializer_make(*ctx, &inertial, &c->inertial);
        if (r > AGES_OK) r = AGES_OK;
    }
    if (r == AGES_OK) {
        out->id = ctx->characters.add(c);
        if (!out->id) r = AGES_ERR_OUT_OF_MEMORY;
    }
    if (r != AGES_OK) {
        c->release(*ctx);
        ctx->host.destroy(c);
    }
    return r;
}

ages_result AGES_CALL mm_destroy(ages_plugin_ctx* ctx, ages_mm_character inst)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return ctx->characters.remove(*ctx, ctx->host, inst.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL mm_set_databases(ages_plugin_ctx* ctx, ages_mm_character inst, const ages_asset_id* databases,
                                       uint32_t count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    MmCharacter* c = ctx->characters.find(inst.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = take_databases(*ctx, *c, databases, count);
    if (r == AGES_OK) {
        // Players and history entries point into the old list.
        c->state.stack.count = 0;
        c->state.picked.count = 0;
        c->state.search_age = kForever;
        c->candidate_count = 0;
    }
    return r;
}

ages_result AGES_CALL mm_debug_candidates(ages_plugin_ctx* ctx, ages_mm_character inst, ages_mm_candidate* out,
                                          uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const MmCharacter* c = ctx->characters.find(inst.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const uint32_t n = c->candidate_count < capacity ? c->candidate_count : capacity;
    for (uint32_t i = 0; i < n; ++i) out[i] = c->candidates[i];
    *out_count = n;
    return AGES_OK;
}

void AGES_CALL mm_update_range(ages_plugin_ctx* ctx, const ages_mm_frame* frame, uint32_t begin, uint32_t end,
                               uint32_t worker_index)
{
    if (!ctx || !frame || frame->size < sizeof(*frame) || frame->version != AGES_MM_FRAME_VERSION ||
        !frame->instances || !frame->inputs || !frame->poses || !frame->pose_offsets)
        return;
    if (end > frame->instance_count) end = uint32_t(frame->instance_count);
    const float dt = mathx::clampf(finite_or(frame->dt, 0.0f), 0.0f, 1.0f);
    anim::ScratchArena arena = ctx->scratch.for_worker(worker_index);
    for (uint32_t i = begin; i < end; ++i) {
        MmCharacter* c = ctx->characters.find(frame->instances[i].id);
        if (!c) continue;
        const uint64_t mark = arena.mark();
        const DatabaseRuntime* runtimes[kMaxDatabases] = {};
        if (check_databases(*ctx, c->view.content_hash, c->databases, c->database_count, runtimes) != AGES_OK)
            continue;
        const Needs n = needs_of(*c, runtimes, c->database_count);
        Scratchpad s = {};
        s.query = arena.alloc<float>(n.dims);
        s.continuing = arena.alloc<float>(n.dims);
        s.projected = arena.alloc<float>(n.projected);
        s.neighbors = arena.alloc<Neighbor>(n.neighbors);
        s.sample = arena.alloc<ages_transform>(c->view.bone_count);
        s.output = arena.alloc<ages_transform>(c->view.bone_count);
        s.clip_curves = arena.alloc<float>(kMaxClipCurves);
        s.player_curves = arena.alloc<float>(n.curves);
        s.curves = arena.alloc<float>(n.curves);
        if (s.query && s.continuing && s.projected && s.neighbors && s.sample && s.output && s.clip_curves &&
            s.player_curves && s.curves) {
            Update u = {*ctx, *frame, *c, frame->inputs[i], s, {}, dt};
            update_character(u, i);
        }
        arena.rewind(mark);
    }
}

// ---- state ----------------------------------------------------------------------

bool mm_characters_save(const ages_plugin_ctx& ctx, BlobWriter& w)
{
    const InstanceTable<MmCharacter>& table = ctx.characters;
    if (!table.pool.save(w)) return false;
    for (uint32_t i = 0; i < table.pool.size(); ++i) {
        const MmCharacter& c = *table.items[table.pool.index_at(i)];
        const uint64_t bones = c.view.bone_count;
        w.put(c.skeleton);
        w.put(c.user_data);
        w.put(c.settings);
        w.put(c.database_count);
        w.write(c.databases, uint64_t(c.database_count) * sizeof(ages_asset_id));
        w.put(c.state);
        w.write(c.history_world, kPoseHistory * sizeof(ages_transform));
        w.write(c.history_model, kPoseHistory * bones * sizeof(ages_transform));
        w.write(c.history_age, kPoseHistory * sizeof(float));
        w.write(c.curve_name_ids, uint64_t(c.settings.curve_count) * sizeof(uint32_t));
        w.write(c.curves, uint64_t(c.settings.curve_count) * sizeof(float));
        w.put(uint32_t(c.inertial ? 1 : 0));
        if (c.inertial) inertializer_write(*c.inertial, w);
    }
    return w.ok();
}

ages_result mm_characters_load(ages_plugin_ctx& ctx, BlobReader& r)
{
    InstanceTable<MmCharacter>& table = ctx.characters;
    ages_result result = table.pool.load(r);
    if (result < 0) return result;
    if (!table.items.resize(table.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < table.pool.size(); ++i) {
        MmCharacter* c = ctx.host.create<MmCharacter>();
        if (!c) return AGES_ERR_OUT_OF_MEMORY;
        // In the table at once, so that a failure below is cleaned up by clear().
        table.items[table.pool.index_at(i)] = c;
        ages_asset_id skeleton = 0;
        uint32_t count = 0;
        ages_asset_id databases[kMaxDatabases];
        if (r.get(&skeleton) < 0 || r.get(&c->user_data) < 0 || r.get(&c->settings) < 0 || r.get(&count) < 0 ||
            !settings_valid(c->settings) || count == 0 || count > kMaxDatabases ||
            r.read(databases, uint64_t(count) * sizeof(ages_asset_id)) < 0 || r.get(&c->state) < 0)
            return AGES_ERR_CORRUPT_DATA;
        const MmState& st = c->state;
        if (st.stack.count > blend::kMaxPlayers || st.picked.count > mm::kHistorySize ||
            st.history_count > kPoseHistory || st.history_newest >= kPoseHistory)
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < st.stack.count; ++k) {
            const blend::Player& p = st.stack.players[k];
            const float sum = p.time + p.play_rate + p.blend_time + p.elapsed;
            if (sum - sum != 0.0f) return AGES_ERR_CORRUPT_DATA;
        }
        result = setup(ctx, *c, skeleton);
        if (result < 0) return result;
        result = take_databases(ctx, *c, databases, count);
        if (result < 0) return result;
        const uint64_t bones = c->view.bone_count;
        uint32_t inertial = 0;
        if (r.read(c->history_world, kPoseHistory * sizeof(ages_transform)) < 0 ||
            r.read(c->history_model, kPoseHistory * bones * sizeof(ages_transform)) < 0 ||
            r.read(c->history_age, kPoseHistory * sizeof(float)) < 0 ||
            r.read(c->curve_name_ids, uint64_t(c->settings.curve_count) * sizeof(uint32_t)) < 0 ||
            r.read(c->curves, uint64_t(c->settings.curve_count) * sizeof(float)) < 0 || r.get(&inertial) < 0 ||
            inertial > 1)
            return AGES_ERR_CORRUPT_DATA;
        if (inertial) {
            result = inertializer_read(ctx, r, &c->inertial);
            if (result < 0) return result;
            // Its buffers are used with this character's pose and curves.
            if (c->inertial->config.bone_count != c->view.bone_count ||
                c->inertial->config.curve_count != c->settings.curve_count)
                return AGES_ERR_CORRUPT_DATA;
        }
    }
    return AGES_OK;
}

}  // namespace motion
}  // namespace ages
