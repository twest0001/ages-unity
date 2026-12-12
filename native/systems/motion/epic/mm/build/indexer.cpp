// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchAssetIndexer.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchAssetSampler.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_Phase.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchDerivedData.cpp (valid ranges, deviation, weights)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "indexer.hpp"

#include "../features.hpp"
#include "ages/core/dmath.hpp"

namespace ages {
namespace motion {
namespace mm {

using anim::ClipView;
using anim::Transform;

namespace {

// UE's default exclusion at the end of a clip that does not loop.
constexpr float kExcludeTail = 0.3f;
constexpr float kExtrapolationSampleTime = 1.0f / 30.0f;
constexpr uint32_t kCachedPoses = 12;

inline float floor_f(float x) { return __builtin_floorf(x); }
inline float ceil_f(float x) { return __builtin_ceilf(x); }

// `sample` is the root motion over `delta` seconds; continues it for `time`
// seconds (negative = backwards).
Transform extrapolate_root(const Transform& sample, float delta, float time)
{
    const Transform step = time >= 0.0f ? sample : sample.inverse();
    const float multiple = __builtin_fabsf(time) / delta;
    const float whole = floor_f(multiple);
    uint32_t n = whole < 65536.0f ? uint32_t(whole) : 65536u;
    Transform total, power = step;
    for (; n; n >>= 1) {
        if (n & 1u) total = power * total;
        if (n > 1u) power = power * power;
    }
    return anim::transform_blend(Transform::identity(), step, multiple - whole) * total;
}

// Root transform at any clip time: wrapped for a looping clip, else continued
// past the ends.
Transform root_at_time(const ClipView& clip, bool looping, float t)
{
    const float length = clip.duration;
    if (!(length > 0.0f)) return Transform();
    if (looping) {
        float loops = floor_f(t / length);
        loops = loops < -1024.0f ? -1024.0f : loops > 1024.0f ? 1024.0f : loops;
        return clip.root_motion(0.0f, t - loops * length, int32_t(loops));
    }
    const float clamped = t < 0.0f ? 0.0f : t > length ? length : t;
    const float over = t - clamped;
    const float step = length < kExtrapolationSampleTime ? length : kExtrapolationSampleTime;
    if (over < -1.0e-6f) return extrapolate_root(clip.root_motion(0.0f, step, 0), step, over);
    Transform root = clip.root_at(clamped);
    if (over > 1.0e-6f)
        root = extrapolate_root(clip.root_motion(length - step, length, 0), step, over) * root;
    return root;
}

float wrap_or_clamp(float t, float length, bool looping)
{
    if (!(length > 0.0f)) return 0.0f;
    if (looping) {
        const float r = t - floor_f(t / length) * length;
        return r < length ? r : 0.0f;
    }
    return t < 0.0f ? 0.0f : t > length ? length : t;
}

// ---- phase from the foot's speed -------------------------------------------

float value_at(const float* v, int32_t n, int32_t i)
{
    if (i < 0) return (v[1] - v[0]) * float(i) + v[0];
    if (i < n) return v[i];
    return (v[n - 1] - v[n - 2]) * float(i - (n - 1)) + v[n - 1];
}

ages_vec3 position_at(const ages_vec3* v, int32_t n, int32_t i)
{
    if (i < 0) return dmath::add(dmath::scale(dmath::sub(v[1], v[0]), float(i)), v[0]);
    if (i < n) return v[i];
    return dmath::add(dmath::scale(dmath::sub(v[n - 1], v[n - 2]), float(i - (n - 1))), v[n - 1]);
}

struct Extremum {
    bool is_max;
    int32_t index;
    float value;
};

// Phases (sine, cosine, scaled by certainty) from the speed of a bone: the
// phase is 0 where the speed is lowest and 0.5 where it is highest.
bool phases_from_positions(Host host, const ages_vec3* positions, int32_t n, float rate, float unit,
                           float* out)
{
    if (n < 2) return false;
    Array<float> signal(host, AGES_MEM_TEMP), smooth(host, AGES_MEM_TEMP);
    Array<Extremum> marks(host, AGES_MEM_TEMP);
    if (!signal.resize(uint32_t(n)) || !smooth.resize(uint32_t(n))) return false;

    int32_t half = int32_t(ceil_f(0.2f * rate));
    if (half < 1) half = 1;
    for (int32_t i = 0; i < n; ++i)
        signal[i] = dmath::length(dmath::sub(position_at(positions, n, i + half),
                                             position_at(positions, n, i - half)));
    int32_t window = int32_t(ceil_f(0.3f * rate));
    if (window < 1) window = 1;
    for (int32_t i = -window; i != window; ++i) smooth[0] += value_at(signal.data(), n, i);
    for (int32_t i = 1; i != n; ++i)
        smooth[i] = smooth[i - 1] - value_at(signal.data(), n, i - window - 1) +
                    value_at(signal.data(), n, i + window);
    for (int32_t i = 0; i != n; ++i) smooth[i] /= float(2 * window + 1);

    int32_t state = 0;  // 1 rising, -1 falling
    for (int32_t i = 1; i < n; ++i) {
        const float prev = smooth[i - 1], value = smooth[i];
        if (state == 0) {
            state = value > prev ? 1 : value < prev ? -1 : 0;
        } else if (state > 0 ? value < prev : value > prev) {
            if (!marks.push(Extremum{state > 0, i - 1, prev})) return false;
            state = -state;
        }
    }

    // Extend the pattern to both ends of the range.
    const int32_t count = int32_t(marks.size());
    if (count == 0) {
        const bool starts_high = smooth[0] > smooth[n - 1];
        if (!marks.push(Extremum{starts_high, 0, smooth[0]}) ||
            !marks.push(Extremum{!starts_high, n - 1, smooth[n - 1]}))
            return false;
    } else {
        int32_t head, tail;
        if (count > 2) {
            head = marks[2].index - marks[1].index;
            tail = marks[count - 2].index - marks[count - 3].index;
        } else if (count > 1) {
            head = marks[1].index - marks[0].index;
            tail = marks[count - 1].index - marks[count - 2].index;
        } else {
            head = marks[0].index;
            tail = (n - 1) - marks[0].index;
        }
        Extremum first = {!marks[0].is_max, marks[0].index - head, count > 1 ? marks[1].value : smooth[0]};
        if (first.index > 0) first.index = 0;
        Extremum last = {!marks[count - 1].is_max, marks[count - 1].index + tail,
                         count > 1 ? marks[count - 2].value : smooth[n - 1]};
        if (last.index < n - 1) last.index = n - 1;
        const bool add_first = marks[0].index > 0;
        const bool add_last = marks[count - 1].index < n - 1;
        if (add_first && !marks.insert(0, first)) return false;
        if (add_last && !marks.push(last)) return false;
    }

    const int32_t last = int32_t(marks.size()) - 1;
    int32_t k = 1;
    for (int32_t i = 0; i < n; ++i) {
        while (k <= last && i >= marks[k].index) ++k;
        float phase, certainty;
        if (k <= last) {
            const float ratio = float(i - marks[k - 1].index) / float(marks[k].index - marks[k - 1].index);
            phase = (marks[k - 1].is_max ? 0.5f : 0.0f) + ratio * 0.5f;
            const float delta = __builtin_fabsf(marks[k - 1].value - marks[k].value);
            const float next = k < last ? __builtin_fabsf(marks[k].value - marks[k + 1].value) : delta;
            certainty = 1.0f + (delta * (1.0f - ratio) + next * ratio) / unit * 0.1f;
        } else {
            phase = marks[last].is_max ? 0.5f : 0.0f;
            certainty = 1.0f + (last > 0 ? __builtin_fabsf(marks[last].value - marks[last - 1].value) : 0.0f) /
                                   unit * 0.1f;
        }
        float s, c;
        dmath::sincos(phase * 6.28318530717959f, &s, &c);
        out[2 * i] = s * certainty;
        out[2 * i + 1] = c * certainty;
    }
    return true;
}

// ---- sampling one range ----------------------------------------------------

struct CachedPose {
    float time;
    uint32_t stamp;
};

struct RangeSampler {
    const IndexContext& ctx;
    const ClipView& clip;
    const Mirror* mirror;
    const Range& range;
    bool looping;
    float time;  // of the pose being indexed

    Array<ages_transform> local, model;  // kCachedPoses poses
    Array<float> curves;                 // kCachedPoses curve sets
    CachedPose cache[kCachedPoses] = {};
    uint32_t clock = 0;

    // Phase tables, one per bone that asks for one.
    Array<int32_t> phase_bones;
    Array<float> phase_tables;  // [bones][pose_count][2]
    bool failed = false;

    bool init()
    {
        local.init(ctx.host, AGES_MEM_TEMP);
        model.init(ctx.host, AGES_MEM_TEMP);
        curves.init(ctx.host, AGES_MEM_TEMP);
        phase_bones.init(ctx.host, AGES_MEM_TEMP);
        phase_tables.init(ctx.host, AGES_MEM_TEMP);
        const uint32_t n = ctx.skeleton->bone_count;
        return local.resize(n) && model.resize(n * kCachedPoses) &&
               curves.resize(clip.curve_count * kCachedPoses);
    }

    // Cache slot holding the pose at clip time t.
    uint32_t pose(float t)
    {
        uint32_t oldest = 0;
        for (uint32_t i = 0; i < kCachedPoses; ++i) {
            if (cache[i].stamp && cache[i].time == t) {
                cache[i].stamp = ++clock;
                return i;
            }
            if (cache[i].stamp < cache[oldest].stamp) oldest = i;
        }
        const uint32_t n = ctx.skeleton->bone_count;
        clip.sample(t, false, local.data(),
                    clip.curve_count ? curves.data() + oldest * clip.curve_count : nullptr);
        if (mirror) mirror_pose(*mirror, local.data());
        ages_transform* m = model.data() + oldest * n;
        for (uint32_t b = 0; b < n; ++b) {
            const int32_t p = ctx.skeleton->parents[b];
            m[b] = p < 0 ? local[b]
                         : (Transform::from(local[b]) * Transform::from(m[p])).to_ages();
        }
        cache[oldest] = CachedPose{t, ++clock};
        return oldest;
    }

    Transform root(float t) const
    {
        const Transform r = root_at_time(clip, looping, t);
        return mirror ? mirror_root(*mirror, r) : r;
    }

    Transform bone(float offset, int32_t b)
    {
        const float t = time + offset;
        if (b < 0) return root(t);
        const uint32_t slot = pose(wrap_or_clamp(t, clip.duration, looping));
        return Transform::from(model[slot * ctx.skeleton->bone_count + uint32_t(b)]) * root(t);
    }

    float curve(float offset, uint32_t name_id)
    {
        for (uint32_t c = 0; c < clip.curve_count; ++c) {
            if (clip.curve_name_ids[c] != name_id) continue;
            const uint32_t slot = pose(wrap_or_clamp(time + offset, clip.duration, looping));
            return curves[slot * clip.curve_count + c];
        }
        return 0.0f;
    }

    // Phase from the contact windows of `bone` (their starts are phase 0), or
    // false if the clip has none.
    bool contact_phase(float t, int32_t b, float* out2) const
    {
        const int32_t source = mirror ? mirror->partners[b] : b;
        const float length = clip.duration;
        t = wrap_or_clamp(t, length, looping);
        float first = 0, second = 0, last = 0, before_last = 0, prev = 0, next = 0;
        bool have_prev = false, have_next = false;
        uint32_t count = 0;
        for (uint32_t i = 0; i < clip.event_count; ++i) {  // sorted by start time
            const ages_clip_event& e = clip.events[i];
            if (e.kind != AGES_CLIP_EVENT_CONTACT || e.params[0] != float(source)) continue;
            if (count == 0) first = e.start_time;
            if (count == 1) second = e.start_time;
            before_last = last;
            last = e.start_time;
            ++count;
            if (e.start_time <= t) {
                prev = e.start_time;
                have_prev = true;
            } else if (!have_next) {
                next = e.start_time;
                have_next = true;
            }
        }
        if (count == 0) return false;
        if (!have_prev) prev = looping ? last - length : first - (count > 1 ? second - first : length);
        if (!have_next) next = looping ? first + length : last + (count > 1 ? last - before_last : length);
        const float period = next - prev;
        float phase = period > 1.0e-6f ? (t - prev) / period : 0.0f;
        phase -= floor_f(phase);
        float s, c;
        dmath::sincos(phase * 6.28318530717959f, &s, &c);
        out2[0] = s;
        out2[1] = c;
        return true;
    }

    void phase(float offset, int32_t b, float* out2)
    {
        out2[0] = 0.0f;
        out2[1] = 0.0f;
        if (b < 0) b = 0;
        if (contact_phase(time + offset, b, out2)) return;
        const uint32_t n = range.pose_count;
        uint32_t table = 0;
        while (table < phase_bones.size() && phase_bones[table] != b) ++table;
        if (table == phase_bones.size()) {
            Array<ages_vec3> positions(ctx.host, AGES_MEM_TEMP);
            if (!positions.resize(n) || !phase_bones.push(b) || !phase_tables.resize((table + 1) * n * 2)) {
                failed = true;
                return;
            }
            for (uint32_t i = 0; i < n; ++i) {
                const float t = sample_time(i);
                const uint32_t slot = pose(wrap_or_clamp(t, clip.duration, looping));
                positions[i] = model[slot * ctx.skeleton->bone_count + uint32_t(b)].pos;
            }
            // A single pose has no speed: its phase stays zero.
            if (n >= 2 && !phases_from_positions(ctx.host, positions.data(), int32_t(n), ctx.sample_rate,
                                                 ctx.space->cm(1.0f), phase_tables.data() + table * n * 2))
                failed = true;
        }
        int32_t i = int32_t(floor_f((time + offset) * ctx.sample_rate + 0.5f)) - range.first_sample;
        if (looping) {
            i %= int32_t(n);
            if (i < 0) i += int32_t(n);
        }
        i = i < 0 ? 0 : i >= int32_t(n) ? int32_t(n) - 1 : i;
        out2[0] = phase_tables[(table * n + uint32_t(i)) * 2];
        out2[1] = phase_tables[(table * n + uint32_t(i)) * 2 + 1];
    }

    float event_distance(float offset, uint32_t name_id) const
    {
        const float t = time + offset;
        const float length = clip.duration;
        const float now = wrap_or_clamp(t, length, looping);
        float wait = -1.0f;
        for (uint32_t i = 0; i < clip.event_count; ++i) {
            const ages_clip_event& e = clip.events[i];
            if (e.name_id != name_id) continue;
            float until = e.start_time - now;
            if (until < 0.0f) {
                if (!looping) continue;
                until += length;
            }
            if (wait < 0.0f || until < wait) wait = until;
        }
        if (!(wait > 0.0f)) return 0.0f;
        const float steps_f = ceil_f(wait * ctx.sample_rate);
        const uint32_t steps = steps_f < 4096.0f ? uint32_t(steps_f) : 4096u;
        float path = 0.0f;
        ages_vec3 at = root(t).t;
        for (uint32_t i = 1; i <= steps; ++i) {
            const ages_vec3 to = root(t + wait * float(i) / float(steps)).t;
            path += dmath::distance(at, to);
            at = to;
        }
        return path;
    }

    float sample_time(uint32_t i) const
    {
        const float t = float(range.first_sample + int32_t(i)) / ctx.sample_rate;
        return t < clip.duration ? t : clip.duration;
    }
};

Transform sample_bone(void* user, float time, int32_t bone)
{
    return static_cast<RangeSampler*>(user)->bone(time, bone);
}
float sample_curve(void* user, float time, uint32_t name_id)
{
    return static_cast<RangeSampler*>(user)->curve(time, name_id);
}
void sample_phase(void* user, float time, int32_t bone, float* out2)
{
    static_cast<RangeSampler*>(user)->phase(time, bone, out2);
}
float sample_distance(void* user, float time, uint32_t name_id)
{
    return static_cast<RangeSampler*>(user)->event_distance(time, name_id);
}

}  // namespace

ages_result valid_ranges(const ClipView& clip, const ages_mm_db_entry& entry, bool looping,
                         Array<TimeRange>* out)
{
    TimeRange base = {entry.sample_start, entry.sample_end};
    if (entry.sample_start == 0.0f && entry.sample_end == 0.0f) base = TimeRange{0.0f, clip.duration};
    if (!(base.min >= 0.0f)) base.min = 0.0f;
    if (!(base.max <= clip.duration)) base.max = clip.duration;
    if (!looping && base.max > clip.duration - kExcludeTail) base.max = clip.duration - kExcludeTail;
    out->clear();
    if (!(base.min <= base.max)) return AGES_OK;
    if (!out->push(base)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < clip.event_count; ++i) {
        const ages_clip_event& e = clip.events[i];
        if (e.kind != AGES_CLIP_EVENT_MM_EXCLUDE) continue;
        for (uint32_t r = out->size(); r-- > 0;) {
            const TimeRange range = (*out)[r];
            if (e.end_time < range.min || e.start_time > range.max) continue;
            // Keep what is strictly before and after the excluded window.
            (*out)[r] = TimeRange{range.min, e.start_time - 1.0e-4f};
            const TimeRange after = {e.end_time + 1.0e-4f, range.max};
            if (after.min <= after.max && !out->insert(r + 1, after)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return AGES_OK;
}

ages_result index_range(const IndexContext& ctx, const ClipView& clip, const Mirror* mirror,
                        const Range& range, float* values, PoseMeta* meta)
{
    RangeSampler s = {ctx, clip, mirror, range, range.looping != 0, 0.0f, {}, {}, {}, {}, 0, {}, {}, false};
    if (!s.init()) return AGES_ERR_OUT_OF_MEMORY;
    const FeatureSampler sampler = {&s, sample_bone, sample_curve, sample_phase, sample_distance};

    for (uint32_t i = 0; i < range.pose_count; ++i) {
        s.time = s.sample_time(i);
        float* row = values + uint64_t(i) * ctx.dims;
        for (uint32_t c = 0; c < ctx.channel_count; ++c)
            extract_feature(ctx.channels[c], *ctx.space, sampler, row + ctx.channels[c].data_offset);
        for (uint32_t d = 0; d < ctx.dims; ++d)
            if (!(row[d] - row[d] == 0.0f)) row[d] = 0.0f;

        PoseMeta& m = meta[i];
        m.cost_addend = ctx.base_cost_bias;
        m.flags = 0;
        for (uint32_t e = 0; e < clip.event_count; ++e) {
            const ages_clip_event& ev = clip.events[e];
            if (ev.start_time > s.time || ev.end_time < s.time) continue;
            if (ev.kind == AGES_CLIP_EVENT_MM_BLOCK) m.flags |= kPoseBlockTransition;
            if (ev.kind == AGES_CLIP_EVENT_MM_COST_ADDEND && ev.params[0] - ev.params[0] == 0.0f)
                m.cost_addend = ev.params[0];
        }
        if (range.looping) m.cost_addend += ctx.looping_cost_bias;
    }
    return s.failed ? AGES_ERR_OUT_OF_MEMORY : AGES_OK;
}

ages_result preprocess_weights(Host host, const anim::Space& space, const Channel* channels,
                               uint32_t channel_count, int32_t preprocessor, const float* values,
                               uint32_t pose_count, uint32_t dims, float* weights_sqrt)
{
    float sum = 0.0f;
    for (uint32_t c = 0; c < channel_count; ++c)
        for (uint32_t d = 0; d < channels[c].cardinality; ++d) {
            weights_sqrt[channels[c].data_offset + d] = channels[c].weight;
            sum += channels[c].weight;
        }
    const bool normalize = preprocessor != AGES_MM_PREPROCESS_NONE;
    for (uint32_t d = 0; d < dims; ++d) {
        if (normalize && sum > 1.0e-8f) weights_sqrt[d] /= sum;
        weights_sqrt[d] = dmath::sqrt(weights_sqrt[d]);
    }
    if (!normalize || pose_count == 0) return AGES_OK;

    // Mean distance of each channel's values from their mean.
    Array<double> mean(host, AGES_MEM_TEMP);
    for (uint32_t c = 0; c < channel_count; ++c) {
        const Channel& channel = channels[c];
        const uint32_t n = channel.cardinality;
        if (!mean.resize(0) || !mean.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t p = 0; p < pose_count; ++p)
            for (uint32_t d = 0; d < n; ++d) mean[d] += values[uint64_t(p) * dims + channel.data_offset + d];
        for (uint32_t d = 0; d < n; ++d) mean[d] /= pose_count;
        double total = 0.0;
        for (uint32_t p = 0; p < pose_count; ++p) {
            double sq = 0.0;
            for (uint32_t d = 0; d < n; ++d) {
                const double x = values[uint64_t(p) * dims + channel.data_offset + d] - mean[d];
                sq += x * x;
            }
            total += __builtin_sqrt(sq);
        }
        float deviation = float(total / pose_count);
        // UE's floor of 0.1 (cm for lengths): smaller spreads are left unscaled.
        const float unit = (channel.flags & kChannelLength) ? space.cm(1.0f) : 1.0f;
        if (!(deviation > 0.1f * unit)) deviation = unit;
        for (uint32_t d = 0; d < n; ++d) weights_sqrt[channel.data_offset + d] /= deviation;
    }
    return AGES_OK;
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
