// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundMidSideNodes.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundStereoPannerNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundITDPannerNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Op functions over a POD state; reset rebuilds the state.
//  - Mid/side: the side gain fades when only it changes (5.9 compares the mid
//    gain alone and keeps a stale previous side gain).
//  - Stereo panner: a Panning Law change takes effect at once, not only when Pan
//    Amount changes. The linear law is kept as it is: Pan Amount 1 is all left.
//  - ITD panner: Head Width is in metres (5.9 centimetres, default 34). 5.9
//    compares the previous gain with the unused current delay and the new
//    parameters with the wrong members; both compare like with like here.
#include "epic/dsp/array_math.hpp"
#include "epic/dsp/delay.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"
#include "src/amath.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr float kSqrt2 = 1.4142135623730950488f;

// ---- mid/side ----------------------------------------------------------------------
namespace midside {

enum { kFirst, kSecond, kSpread, kEqualPower };

constexpr OpVertex kEncodeInputs[] = {
    audio_vertex("In Left", "The left audio channel to convert."),
    audio_vertex("In Right", "The right audio channel to convert."),
    float_vertex("Spread Amount", "Amount of Stereo Spread. 0.0 is no spread, 0.5 is the original signal, and 1.0 is full wide.", 0.5f),
    bool_vertex("Equal Power", "Whether an equal power relationship between the mid and side signals should be maintained.", false),
};
constexpr OpVertex kEncodeOutputs[] = {
    audio_vertex("Out Mid", "The Mid content from the audio signal."),
    audio_vertex("Out Side", "The Side content from the audio signal."),
};
constexpr OpVertex kDecodeInputs[] = {
    audio_vertex("In Mid", "The mid audio channel to convert."),
    audio_vertex("In Side", "The side audio channel to convert."),
    float_vertex("Spread Amount", "Amount of Stereo Spread. 0.0 is no spread, 0.5 is the original signal, and 1.0 is full wide.", 0.5f),
    bool_vertex("Equal Power", "Whether an equal power relationship between the mid and side signals should be maintained.", false),
};
constexpr OpVertex kDecodeOutputs[] = {
    audio_vertex("Out Left", "The left audio channel which has been processed."),
    audio_vertex("Out Right", "The Right audio channel which has been processed."),
};

float spread_amount(const void* const* inputs) { return dsp::clamp_of(float_in(inputs, kSpread), 0.0f, 1.0f); }

struct Scales {
    float mid;
    float side;
};

Scales scales_of(float spread, bool equal_power)
{
    const float angle = spread * 0.5f * amath::kPi;
    Scales s = {amath::cos(angle) * kSqrt2, amath::sin(angle) * kSqrt2};
    if (!equal_power) {
        s.mid = dsp::clamp_of(s.mid, 0.0f, 1.0f);
        s.side = dsp::clamp_of(s.side, 0.0f, 1.0f);
    }
    return s;
}

struct State {
    struct Args {
        float spread;
        int32_t equal_power;
    };
    Args args;
    Scales scales;
    Scales previous_scales;
    float previous_spread;
    int32_t previous_equal_power;

    static Args make_args(const Settings&, const void* const* inputs)
    {
        return {spread_amount(inputs), bool_in(inputs, kEqualPower) ? 1 : 0};
    }
    void build(Carver&)
    {
        previous_spread = args.spread;
        previous_equal_power = args.equal_power;
        scales = scales_of(args.spread, args.equal_power != 0);
        previous_scales = scales;
    }

    void update(const void* const* inputs)
    {
        const float spread = spread_amount(inputs);
        const int32_t equal_power = bool_in(inputs, kEqualPower) ? 1 : 0;
        if (!dsp::is_nearly_equal(spread, previous_spread) || previous_equal_power != equal_power) {
            scales = scales_of(spread, equal_power != 0);
            previous_spread = spread;
            previous_equal_power = equal_power;
        }
    }

    // Writes in * the mid and side scales, ramping across the block after a change.
    void apply(const float* in_mid, const float* in_side, float* out_mid, float* out_side, int32_t frames)
    {
        if (dsp::is_nearly_equal(previous_scales.mid, scales.mid)
            && dsp::is_nearly_equal(previous_scales.side, scales.side)) {
            dsp::array_multiply_by_constant(in_mid, frames, scales.mid, out_mid);
            dsp::array_multiply_by_constant(in_side, frames, scales.side, out_side);
        } else {
            dsp::array_fade(in_mid, frames, previous_scales.mid, scales.mid, out_mid);
            dsp::array_fade(in_side, frames, previous_scales.side, scales.side, out_side);
            previous_scales = scales;
        }
    }
};

void encode_execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    s.update(ctx.inputs);
    const int32_t frames = ctx.settings->block_frames;
    float* mid = audio_out(ctx, 0);
    float* side = audio_out(ctx, 1);
    dsp::encode_mid_side(audio_in(ctx.inputs, kFirst), audio_in(ctx.inputs, kSecond), mid, side, frames);
    s.apply(mid, side, mid, side, frames);
}

void decode_execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    s.update(ctx.inputs);
    const int32_t frames = ctx.settings->block_frames;
    float* left = audio_out(ctx, 0);
    float* right = audio_out(ctx, 1);
    s.apply(audio_in(ctx.inputs, kFirst), audio_in(ctx.inputs, kSecond), left, right, frames);
    dsp::decode_mid_side(left, right, left, right, frames);
}

} // namespace midside

// ---- stereo panner -----------------------------------------------------------------
namespace pan {

enum { kIn, kAmount, kLaw };
enum { kEqualPower, kLinear };

constexpr char kLawEnum[] = "ages.enum.panning_law";
constexpr EnumEntryDesc kLaws[] = {
    {kEqualPower, 0, "EqualPower", "Equal Power"},
    {kLinear, 0, "Linear", "Linear"},
};

constexpr OpVertex kInputs[] = {
    audio_vertex("In", "The input audio to pan."),
    float_vertex("Pan Amount", "The amount of pan. -1.0 is full left, 1.0 is full right.", 0.0f),
    enum_vertex("Panning Law", "Which panning law should be used for the stereo panner.", kLawEnum, kEqualPower),
};
constexpr OpVertex kOutputs[] = {
    audio_vertex("Out Left", "Left channel audio output."),
    audio_vertex("Out Right", "Right channel audio output."),
};

float pan_amount(const void* const* inputs) { return dsp::clamp_of(float_in(inputs, kAmount), -1.0f, 1.0f); }
int32_t panning_law(const void* const* inputs) { return int_in(inputs, kLaw) == kLinear ? kLinear : kEqualPower; }

struct Gains {
    float left;
    float right;
};

Gains gains_of(float amount, int32_t law)
{
    const float fraction = 0.5f * (amount + 1.0f);
    if (law == kEqualPower) {
        const float angle = 0.5f * amath::kPi * fraction;
        return {amath::cos(angle), amath::sin(angle)};
    }
    return {fraction, 1.0f - fraction};
}

struct State {
    struct Args {
        float amount;
        int32_t law;
    };
    Args args;
    Gains gains;
    float previous_amount;
    int32_t previous_law;

    static Args make_args(const Settings&, const void* const* inputs)
    {
        return {pan_amount(inputs), panning_law(inputs)};
    }
    void build(Carver&)
    {
        previous_amount = args.amount;
        previous_law = args.law;
        gains = gains_of(args.amount, args.law);
    }
};

void execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    const float amount = pan_amount(ctx.inputs);
    const int32_t law = panning_law(ctx.inputs);
    const float* in = audio_in(ctx.inputs, kIn);
    float* left = audio_out(ctx, 0);
    float* right = audio_out(ctx, 1);
    const int32_t frames = ctx.settings->block_frames;
    if (dsp::is_nearly_equal(s.previous_amount, amount) && s.previous_law == law) {
        dsp::array_multiply_by_constant(in, frames, s.gains.left, left);
        dsp::array_multiply_by_constant(in, frames, s.gains.right, right);
    } else {
        const Gains gains = gains_of(amount, law);
        dsp::array_fade(in, frames, s.gains.left, gains.left, left);
        dsp::array_fade(in, frames, s.gains.right, gains.right, right);
        s.previous_amount = amount;
        s.previous_law = law;
        s.gains = gains;
    }
}

} // namespace pan

// ---- ITD panner --------------------------------------------------------------------
namespace itd {

enum { kIn, kAngle, kDistance, kHeadWidth };

constexpr float kMaxDelaySeconds = 0.5f;
constexpr float kMaxHeadWidth = 100.0f;
constexpr float kSpeedOfSound = 343.0f;

constexpr OpVertex with_display_name(OpVertex v, const char* display_name)
{
    v.display_name = display_name;
    return v;
}

constexpr OpVertex kInputs[] = {
    audio_vertex("In", "The input audio to spatialize."),
    float_vertex("Angle", "The sound source angle in degrees. 90 degrees is in front, 0 degrees is to the right, 270 degrees is behind, 180 degrees is to the left.", 90.0f),
    float_vertex("Distance Factor", "The normalized distance factor (0.0 to 1.0) to use for ILD (Inter-aural level difference) calculations. 0.0 is near, 1.0 is far. The further away something is the less there is a difference in levels (gain) between the ears.", 0.0f),
    with_display_name(float_vertex("Head Width", "The width of the listener head to use for ITD calculations in metres.", 0.34f),
                      "Head Width (m)"),
};
constexpr OpVertex kOutputs[] = {
    audio_vertex("Out Left", "Left channel audio output."),
    audio_vertex("Out Right", "Right channel audio output."),
};

struct Placement {
    float angle;
    float distance;
    float head_width;
};

Placement placement_of(const void* const* inputs)
{
    return {dsp::clamp_of(float_in(inputs, kAngle), 0.0f, 360.0f),
            dsp::clamp_of(float_in(inputs, kDistance), 0.0f, 1.0f),
            dsp::clamp_of(float_in(inputs, kHeadWidth), 0.0f, kMaxHeadWidth)};
}

struct State {
    struct Args {
        float sample_rate;
        Placement placement;
    };
    Args args;
    dsp::Delay left;
    dsp::Delay right;
    Placement current;
    float left_gain;
    float right_gain;
    float previous_left_gain;
    float previous_right_gain;

    static Args make_args(const Settings& settings, const void* const* inputs)
    {
        return {(float)settings.sample_rate, placement_of(inputs)};
    }

    void build(Carver& carver)
    {
        left.init(carver, args.sample_rate, kMaxDelaySeconds);
        right.init(carver, args.sample_rate, kMaxDelaySeconds);
        const float factor = dsp::ExponentialEase::factor_for_tau(0.1f, args.sample_rate);
        left.set_ease_factor(factor);
        right.set_ease_factor(factor);
        current = args.placement;
        update(true);
        previous_left_gain = left_gain;
        previous_right_gain = right_gain;
    }

    // The gains and the two ears' delays of `current`.
    void update(bool is_init)
    {
        const float radians = (current.angle / 360.0f) * 2.0f * amath::kPi;
        const float x = amath::cos(radians);
        const float y = amath::sin(radians);
        const float radius = 0.5f * current.head_width;
        const float fraction = (x + 1.0f) * 0.5f;
        const float pan_angle = 0.5f * amath::kPi * fraction;
        const float pan_left = amath::cos(pan_angle);
        const float pan_right = amath::sin(pan_angle);
        left_gain = pan_left + (0.5f - pan_left) * current.distance;
        right_gain = pan_right + (0.5f - pan_right) * current.distance;

        const float to_left_ear = dsp::sqrt_of(y * y + (radius + x) * (radius + x));
        const float to_right_ear = dsp::sqrt_of(y * y + (radius - x) * (radius - x));
        const float delta_seconds = (to_left_ear - to_right_ear) / kSpeedOfSound;
        left.set_eased_delay_msec(delta_seconds > 0.0f ? 1000.0f * delta_seconds : 0.0f, is_init);
        right.set_eased_delay_msec(delta_seconds > 0.0f ? 0.0f : -1000.0f * delta_seconds, is_init);
    }
};

void execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    const Placement p = placement_of(ctx.inputs);
    if (!dsp::is_nearly_equal(p.angle, s.current.angle) || !dsp::is_nearly_equal(p.distance, s.current.distance)
        || !dsp::is_nearly_equal(p.head_width, s.current.head_width)) {
        s.current = p;
        s.update(false);
    }

    const float* in = audio_in(ctx.inputs, kIn);
    float* out_left = audio_out(ctx, 0);
    float* out_right = audio_out(ctx, 1);
    const int32_t frames = ctx.settings->block_frames;
    for (int32_t i = 0; i < frames; ++i) {
        out_left[i] = s.left.process_audio_sample(ctx.state, in[i]);
        out_right[i] = s.right.process_audio_sample(ctx.state, in[i]);
    }
    if (dsp::is_nearly_equal(s.previous_left_gain, s.left_gain)
        && dsp::is_nearly_equal(s.previous_right_gain, s.right_gain)) {
        dsp::array_multiply_by_constant_in_place(out_left, frames, s.previous_left_gain);
        dsp::array_multiply_by_constant_in_place(out_right, frames, s.previous_right_gain);
    } else {
        dsp::array_fade(out_left, frames, s.previous_left_gain, s.left_gain);
        dsp::array_fade(out_right, frames, s.previous_right_gain, s.right_gain);
        s.previous_left_gain = s.left_gain;
        s.previous_right_gain = s.right_gain;
    }
}

} // namespace itd

} // namespace

const EnumDesc g_enum_panning_law = {pan::kLawEnum, pan::kLaws, count_of(pan::kLaws), 0};

const OpDesc g_op_stereo_ms_encode = {
    "ages.stereo.ms_encode", "ages.stereo.ms_encode", "", "Mid-Side Encode", "Spatialization",
    "Converts a left/right stereo signal to mid/side and scales the two by the spread.",
    1, 0, 1, 16,
    midside::kEncodeInputs, count_of(midside::kEncodeInputs), count_of(midside::kEncodeOutputs),
    midside::kEncodeOutputs,
    op_state_size<midside::State, midside::State::make_args>, op_init<midside::State, midside::State::make_args>,
    midside::encode_execute, op_reset<midside::State, midside::State::make_args, 2>, nullptr, nullptr,
};

const OpDesc g_op_stereo_ms_decode = {
    "ages.stereo.ms_decode", "ages.stereo.ms_decode", "", "Mid-Side Decode", "Spatialization",
    "Scales a mid/side signal by the spread and converts it to left/right stereo.",
    1, 0, 1, 16,
    midside::kDecodeInputs, count_of(midside::kDecodeInputs), count_of(midside::kDecodeOutputs),
    midside::kDecodeOutputs,
    op_state_size<midside::State, midside::State::make_args>, op_init<midside::State, midside::State::make_args>,
    midside::decode_execute, op_reset<midside::State, midside::State::make_args, 2>, nullptr, nullptr,
};

const OpDesc g_op_spatial_stereo_pan = {
    "ages.spatial.stereo_pan", "ages.spatial.stereo_pan", "", "Stereo Panner", "Spatialization",
    "Pans an input audio signal to left and right outputs.",
    1, 0, 1, 16,
    pan::kInputs, count_of(pan::kInputs), count_of(pan::kOutputs), pan::kOutputs,
    op_state_size<pan::State, pan::State::make_args>, op_init<pan::State, pan::State::make_args>,
    pan::execute, op_reset<pan::State, pan::State::make_args, 2>, nullptr, nullptr,
};

const OpDesc g_op_spatial_itd_pan = {
    "ages.spatial.itd_pan", "ages.spatial.itd_pan", "", "ITD Panner", "Spatialization",
    "Pans an input audio signal using an inter-aural time delay method.",
    1, 0, 1, 16,
    itd::kInputs, count_of(itd::kInputs), count_of(itd::kOutputs), itd::kOutputs,
    op_state_size<itd::State, itd::State::make_args>, op_init<itd::State, itd::State::make_args>,
    itd::execute, op_reset<itd::State, itd::State::make_args, 2>, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
