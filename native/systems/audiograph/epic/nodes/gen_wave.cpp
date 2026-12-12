// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundEngine/Private/MetasoundWavePlayerNode.cpp
//           Engine/Source/Runtime/Engine/Classes/Sound/SoundWaveProxyPlayer.h
//           Engine/Source/Runtime/Engine/Private/SoundWaveProxyPlayer.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/RuntimeResampler.h (event frame mapping)
//           Engine/Source/Runtime/SignalProcessing/Private/RuntimeResampler.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The compressed-wave proxy reader is replaced by a reader over a registered PCM
//    buffer: seek is an index, loop is arithmetic, s16 is converted on read. The
//    node holds the buffer while it plays and releases it when playback ends.
//  - Resampling uses our port of FMultichannelLinearResampler, not
//    FRuntimeResampler. The frame ranges and output frames of the cue, loop and
//    finish events still follow FRuntimeResampler's input position.
//  - The last frame of a block is rendered when a Play or Stop trigger lands on it
//    (5.9 leaves it as it was).
//  - A loop region of no frames plays without looping.
//  - The cue label output is the label's name id (an int32), not a string.
//  - Maintain Audio Sync is kept as a pin; there is no decoder to lag behind.
//  - Vertex data in constant tables; names are ours.
#include "epic/dsp/channel_map.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/linear_resampler.hpp"
#include "epic/dsp/ring_buffer.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

enum { kPlay, kStop, kWave, kStartTime, kPitchShift, kLoop, kLoopStart, kLoopDuration, kMaintainSync };
enum {
    kOnPlay, kOnFinished, kOnNearlyFinished, kOnLooped, kOnCuePoint,
    kCueId, kCueLabel, kLoopRatio, kPlaybackLocation, kPlaybackTime, kAudio
};

constexpr int32_t kMaxSourceChannels = 8;
constexpr int32_t kChunk = 16;           // output frames resampled at a time
constexpr uint32_t kRingCapacity = 1632; // kChunk frames at the largest ratio, 100
constexpr float kMaxPitchOctaves = 6.0f;
constexpr float kMinLoopSeconds = 0.05f;
constexpr int32_t kMaxFrames = 0x3fffffff;

struct WaveState {
    struct Args {
        int32_t out_channels;
        float out_sample_rate;
    };
    Args args;
    uint64_t buffer_id; // the buffer this node holds; 0 = none

    // The player's wave.
    int32_t has_wave;
    int32_t num_frames;
    int32_t source_channels;
    float source_sample_rate;
    float duration;

    int32_t frame_index; // 5.9's SourceFrameIndex: events and positions
    int32_t read_index;  // next frame read into the resampler
    float event_phase;   // FRuntimeResampler's input position, for event frames
    float speed;
    int32_t looping;
    float loop_start_time;
    float loop_duration;
    int32_t loop_start;
    int32_t loop_end;
    int32_t resampling;
    int32_t nearly_finished;
    int32_t playing;

    float gains[kMaxSourceChannels * kMaxSourceChannels]; // [out * source_channels + in]
    dsp::LinearResampler resampler;
    dsp::RingBuffer rings[kMaxSourceChannels];

    void build(Carver& carver)
    {
        speed = 1.0f;
        loop_duration = -1.0f;
        resampler.init(carver, 1, kRingCapacity);
        for (int32_t c = 0; c < kMaxSourceChannels; ++c) rings[c].init(carver, kRingCapacity);
    }

    bool is_looping() const { return looping && loop_end > loop_start; }
    bool finished() const { return has_wave && !is_looping() && frame_index >= num_frames; }

    // `count` frames further on, round the loop.
    int32_t advanced(int32_t index, int32_t count) const
    {
        if (!is_looping()) {
            const int64_t next = (int64_t)index + count;
            return next < num_frames ? (int32_t)next : num_frames;
        }
        if (index >= loop_end) index = loop_start;
        const int64_t to_end = loop_end - index;
        if (count <= to_end) return index + count;
        const int64_t rest = (count - to_end - 1) % (loop_end - loop_start);
        return loop_start + (int32_t)rest + 1;
    }

    // SetLoop.
    void set_loop(bool in_looping, float start_seconds, float duration_seconds)
    {
        looping = in_looping ? 1 : 0;
        loop_start_time = dsp::is_nan(start_seconds) ? 0.0f : start_seconds;
        loop_duration = dsp::is_nan(duration_seconds) ? -1.0f : duration_seconds;
        if (!has_wave) return;

        const float start = dsp::clamp_of(loop_start_time, 0.0f, duration - kMinLoopSeconds);
        float length = loop_duration > 0.0f ? loop_duration : duration - loop_start_time;
        length = dsp::clamp_of(length, kMinLoopSeconds, duration - loop_start_time);

        loop_start = frames_within(__builtin_floorf(start * source_sample_rate));
        const int64_t end = (int64_t)loop_start + frames_within(__builtin_floorf(length * source_sample_rate));
        loop_end = end < num_frames ? (int32_t)end : num_frames;
    }

    // A frame count or index given as a float, held to [0, num_frames].
    int32_t frames_within(float frames) const
    {
        if (!(frames > 0.0f)) return 0;
        return frames >= (float)num_frames ? num_frames : (int32_t)frames;
    }

    // SeekToTime.
    void seek(double seconds)
    {
        const int32_t index = frames_within((float)seconds * source_sample_rate);
        if (index == frame_index) return;
        nearly_finished = 0;
        frame_index = index;
        read_index = index;
    }
};

inline float speed_from_pitch(float semitones)
{
    const float clamped = dsp::clamp_of(semitones, -12.0f * kMaxPitchOctaves, 12.0f * kMaxPitchOctaves);
    return dsp::clamp_of(amath::pow(2.0f, clamped / 12.0f), 0.01f, 100.0f);
}

void release_buffer(const OpContext& ctx, WaveState& s)
{
    if (s.buffer_id) buffer_release(ctx.runtime, s.buffer_id);
    s.buffer_id = 0;
}

void stop_playing(const OpContext& ctx, WaveState& s)
{
    s.playing = 0;
    release_buffer(ctx, s);
}

bool usable(const PcmView& view)
{
    return view.frames && view.frame_count > 0 && view.channels >= 1 &&
           view.channels <= (uint32_t)kMaxSourceChannels && view.sample_rate > 0 &&
           (view.format == AGES_AG_PCM_F32 || view.format == AGES_AG_PCM_S16);
}

// SetSoundWave.
void set_wave(WaveState& s, const PcmView& view)
{
    s.has_wave = 1;
    s.num_frames = view.frame_count < (uint64_t)kMaxFrames ? (int32_t)view.frame_count : kMaxFrames;
    s.source_channels = (int32_t)view.channels;
    s.source_sample_rate = (float)view.sample_rate;
    s.duration = (float)s.num_frames / s.source_sample_rate;
    s.frame_index = 0;
    s.read_index = 0;
    s.event_phase = 0.0f;
    s.nearly_finished = 0;
    s.resampling = 0;
    s.resampler.reset();
    s.resampler.num_channels = s.source_channels;
    for (int32_t c = 0; c < kMaxSourceChannels; ++c) s.rings[c].clear();

    const dsp::ChannelMapParams params = {s.source_channels, s.args.out_channels,
                                          dsp::ChannelMapOrder::InputMajorOrder,
                                          dsp::MonoUpmixMethod::FullVolume, false};
    for (float& gain : s.gains) gain = 0.0f;
    dsp::create_2d_channel_map(params, s.gains);
    s.set_loop(s.looping != 0, s.loop_start_time, s.loop_duration);
}

bool start_playing(const OpContext& ctx, WaveState& s)
{
    const uint64_t id = buffer_in(ctx.inputs, kWave);
    PcmView view;
    if (!id || !buffer_acquire(ctx.runtime, id, &view)) {
        stop_playing(ctx, s);
        return false;
    }
    if (!usable(view)) {
        buffer_release(ctx.runtime, id);
        stop_playing(ctx, s);
        s.has_wave = 0;
        return false;
    }
    release_buffer(ctx, s);
    s.buffer_id = id;

    set_wave(s, view);
    s.speed = speed_from_pitch(float_in(ctx.inputs, kPitchShift));
    s.set_loop(bool_in(ctx.inputs, kLoop), (float)time_in(ctx.inputs, kLoopStart),
               (float)time_in(ctx.inputs, kLoopDuration));
    s.seek(time_in(ctx.inputs, kStartTime));

    if (s.finished()) {
        stop_playing(ctx, s);
        return false;
    }
    s.playing = 1;
    return true;
}

// ---- events ------------------------------------------------------------------------------
// Where the events of one rendered range land: source frames [s, s + n) become
// output frames of the range.
struct EventMap {
    bool resampling;
    float ratio;
    float phase;

    // Output frames produced before `source_frames` into the range.
    int32_t operator()(int32_t source_frames) const
    {
        if (!resampling) return source_frames;
        if (source_frames <= 0) return 0;
        const float relative = (float)(source_frames - 1) - phase;
        if (relative <= 0.0f) return 0;
        return (int32_t)((relative - 1.0f / 65536.0f) / ratio) + 1;
    }
};

void cue_events(const OpContext& ctx, const PcmView& view, const EventMap& map, int32_t first, int64_t last,
                int32_t base)
{
    const ages_ag_cue* latest = nullptr;
    for (uint32_t i = 0; i < view.cue_count; ++i) {
        const ages_ag_cue& cue = view.cues[i];
        if (cue.frame < (uint64_t)first || cue.frame >= (uint64_t)last) continue;
        trigger_out(ctx, kOnCuePoint).trigger_frame(base + map((int32_t)(cue.frame - (uint64_t)first)));
        if (!latest || cue.frame >= latest->frame) latest = &cue;
    }
    if (latest) {
        int_out(ctx, kCueId) = (int32_t)latest->id;
        int_out(ctx, kCueLabel) = (int32_t)latest->label_name_id;
    }
}

// GenerateSourceEvents for `count` source frames rendered from output frame `start`.
void source_events(const OpContext& ctx, WaveState& s, const PcmView& view, const EventMap& map, int32_t start,
                   int32_t count)
{
    int32_t from = s.frame_index;
    if (!s.is_looping()) {
        if (from >= s.num_frames) return;
        cue_events(ctx, view, map, from, (int64_t)from + count, start);
        if ((int64_t)from + count >= s.num_frames)
            trigger_out(ctx, kOnFinished).trigger_frame(map(s.num_frames - from - 1) + start);
        if (!s.nearly_finished && (int64_t)from + 2 * (int64_t)count >= s.num_frames) {
            trigger_out(ctx, kOnNearlyFinished).trigger_frame(start);
            s.nearly_finished = 1;
        }
        return;
    }

    if (from >= s.loop_end) {
        from = s.loop_start;
        trigger_out(ctx, kOnLooped).trigger_frame(start);
    }
    if ((int64_t)from + count <= s.loop_end) {
        cue_events(ctx, view, map, from, (int64_t)from + count, start);
        return;
    }
    const int32_t first = s.loop_end - from;
    cue_events(ctx, view, map, from, s.loop_end, start);
    const int32_t looped_at = map(first - 1) + start;
    trigger_out(ctx, kOnLooped).trigger_frame(looped_at);
    cue_events(ctx, view, map, s.loop_start, (int64_t)s.loop_start + count - first, looped_at);
}

// ---- audio ---------------------------------------------------------------------------------
// One source frame at the read position into `frame`, which it then steps past.
// Past the end of a wave that does not loop: silence.
void read_frame(WaveState& s, const PcmView& view, float* frame)
{
    if (s.is_looping() && s.read_index >= s.loop_end) {
        s.read_index = s.loop_start;
        s.nearly_finished = 0;
    }
    const int32_t index = s.read_index;
    if (index < s.num_frames && (uint64_t)index < view.frame_count) {
        const uint64_t at = (uint64_t)index * view.channels;
        for (int32_t c = 0; c < s.source_channels; ++c) {
            frame[c] = view.format == AGES_AG_PCM_F32
                           ? static_cast<const float*>(view.frames)[at + c]
                           : (float)static_cast<const int16_t*>(view.frames)[at + c] * (1.f / 32767.f);
        }
    } else {
        for (int32_t c = 0; c < s.source_channels; ++c) frame[c] = 0.0f;
    }
    if (s.is_looping() || index < s.num_frames) ++s.read_index;
}

// Mixes one source frame into output frame `at`.
inline void write_frame(const OpContext& ctx, const WaveState& s, const float* frame, int32_t at)
{
    for (int32_t o = 0; o < s.args.out_channels; ++o) {
        const float* gains = s.gains + o * s.source_channels;
        float sum = 0.0f;
        for (int32_t c = 0; c < s.source_channels; ++c) sum += frame[c] * gains[c];
        audio_out(ctx, kAudio + o)[at] = sum;
    }
}

void render_direct(const OpContext& ctx, WaveState& s, const PcmView& view, int32_t start, int32_t end)
{
    float frame[kMaxSourceChannels];
    for (int32_t i = start; i < end; ++i) {
        read_frame(s, view, frame);
        write_frame(ctx, s, frame, i);
    }
}

void render_resampled(const OpContext& ctx, WaveState& s, const PcmView& view, float ratio, int32_t start,
                      int32_t end)
{
    float temp[kMaxSourceChannels][kChunk];
    float frame[kMaxSourceChannels];
    for (int32_t done = start; done < end; done += kChunk) {
        const int32_t count = dsp::min_of(kChunk, end - done);
        // Enough for the resampler to read, and to step past without running dry.
        const int32_t read = s.resampler.num_input_frames_needed(count);
        const int32_t passed =
            dsp::floor_to_int(s.resampler.current_input_frame_index + (float)count * ratio) + 2;
        const int32_t need = dsp::min_of(dsp::max_of(read, passed), (int32_t)kRingCapacity);
        for (int32_t have = (int32_t)s.rings[0].num(); have < need; ++have) {
            read_frame(s, view, frame);
            for (int32_t c = 0; c < s.source_channels; ++c) s.rings[c].push_one(ctx.state, frame[c]);
        }

        dsp::MultichannelView out{};
        for (int32_t c = 0; c < s.source_channels; ++c) out.channels[c] = temp[c];
        out.num_channels = s.source_channels;
        out.num_frames = count;
        const int32_t got = s.resampler.process_and_consume_audio(ctx.state, s.rings, out);

        for (int32_t i = 0; i < count; ++i) {
            for (int32_t c = 0; c < s.source_channels; ++c) frame[c] = i < got ? temp[c][i] : 0.0f;
            write_frame(ctx, s, frame, done + i);
        }
    }
}

void zero_range(const OpContext& ctx, const WaveState& s, int32_t start, int32_t end)
{
    for (int32_t o = 0; o < s.args.out_channels; ++o) zero_audio(audio_out(ctx, kAudio + o) + start, end - start);
}

void render_range(const OpContext& ctx, WaveState& s, int32_t start, int32_t end)
{
    const int32_t frames = end - start;
    if (frames <= 0) return;

    // We hold the buffer; a nested use is only for its view.
    PcmView view;
    if (!buffer_acquire(ctx.runtime, s.buffer_id, &view)) {
        stop_playing(ctx, s);
        zero_range(ctx, s, start, end);
        return;
    }
    buffer_release(ctx.runtime, s.buffer_id);
    if (!usable(view) || (int32_t)view.channels != s.source_channels || s.finished()) {
        stop_playing(ctx, s);
        zero_range(ctx, s, start, end);
        return;
    }

    const float ratio =
        dsp::clamp_of(s.source_sample_rate / s.args.out_sample_rate * s.speed, 0.01f, 100.0f);
    const bool resampling = s.resampling || !dsp::is_nearly_equal(ratio, 1.0f);

    // The source frames FRuntimeResampler would ask for.
    int32_t count = frames;
    float phase = 0.0f;
    if (resampling) {
        s.resampling = 1;
        s.resampler.set_frame_ratio(ratio);
        phase = s.event_phase;
        count = dsp::max_of(0, dsp::floor_to_int((float)(frames - 1) * ratio + phase) + 2);
    }
    source_events(ctx, s, view, EventMap{resampling, ratio, phase}, start, count);

    if (resampling) {
        render_resampled(ctx, s, view, ratio, start, end);
        s.event_phase = phase + (float)frames * ratio - (float)count;
        s.frame_index = s.advanced(s.frame_index, count);
    } else {
        render_direct(ctx, s, view, start, end);
        s.frame_index = s.advanced(s.frame_index, count);
        s.read_index = s.frame_index;
    }
    if (s.finished()) stop_playing(ctx, s);
}

void render_subblocks(const OpContext& ctx, WaveState& s)
{
    const Trigger& play = trigger_in(ctx.inputs, kPlay);
    const Trigger& stop = trigger_in(ctx.inputs, kStop);
    const int32_t block_frames = ctx.settings->block_frames;
    const int32_t no_trigger = block_frames << 1;

    const auto render_to = [&](int32_t from, int32_t to) {
        if (s.playing) render_range(ctx, s, from, to);
        else zero_range(ctx, s, from, to);
    };

    int32_t play_index = 0, stop_index = 0, current = 0, next = 0;
    while (next < block_frames - 1) {
        const int32_t next_play = play_index < play.num_triggered_in_block() ? play[play_index] : no_trigger;
        const int32_t next_stop = stop_index < stop.num_triggered_in_block() ? stop[stop_index] : no_trigger;
        next = dsp::min_of(next_play, next_stop);
        if (next == no_trigger) next = block_frames;
        if (current != next) {
            render_to(current, next);
            current = next;
        }
        if (current == next_play) {
            if (!start_playing(ctx, s)) trigger_out(ctx, kOnFinished).trigger_frame(current);
            ++play_index;
        }
        if (current == next_stop) {
            stop_playing(ctx, s);
            trigger_out(ctx, kOnFinished).trigger_frame(current);
            ++stop_index;
        }
    }
    if (current < block_frames) render_to(current, block_frames);
}

void write_positions(const OpContext& ctx, const WaveState& s)
{
    float ratio = 0.0f, location = 0.0f;
    double time = 0.0;
    if (s.has_wave) {
        if (s.is_looping())
            ratio = (float)(s.frame_index - s.loop_start) / (float)(s.loop_end - s.loop_start);
        location = (float)s.frame_index / (float)s.num_frames;
        time = (double)((float)s.frame_index / s.source_sample_rate);
    }
    float_out(ctx, kLoopRatio) = ratio;
    float_out(ctx, kPlaybackLocation) = location;
    time_out(ctx, kPlaybackTime) = time;
}

// ---- op functions ----------------------------------------------------------------------------
template <int32_t kOut>
WaveState::Args wave_args(const Settings& settings)
{
    return {kOut, (float)settings.sample_rate};
}

template <int32_t kOut>
uint64_t wave_state_size(const OpCreate& create)
{
    return build_state<WaveState>(nullptr, wave_args<kOut>(*create.settings));
}

template <int32_t kOut>
ages_result wave_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<WaveState>(ctx.state, wave_args<kOut>(*create.settings));
    return AGES_OK;
}

void wave_execute(const OpContext& ctx)
{
    WaveState& s = state_of<WaveState>(ctx);
    trigger_out(ctx, kOnPlay) = trigger_in(ctx.inputs, kPlay);
    trigger_out(ctx, kOnFinished).advance_block();
    trigger_out(ctx, kOnNearlyFinished).advance_block();
    trigger_out(ctx, kOnCuePoint).advance_block();
    trigger_out(ctx, kOnLooped).advance_block();

    s.speed = speed_from_pitch(float_in(ctx.inputs, kPitchShift));
    s.set_loop(bool_in(ctx.inputs, kLoop), (float)time_in(ctx.inputs, kLoopStart),
               (float)time_in(ctx.inputs, kLoopDuration));
    render_subblocks(ctx, s);
    write_positions(ctx, s);
}

void wave_reset(const OpContext& ctx)
{
    WaveState& s = state_of<WaveState>(ctx);
    release_buffer(ctx, s);
    const WaveState::Args args = s.args;
    build_state<WaveState>(ctx.state, args);
    for (int32_t i = kOnPlay; i <= kOnCuePoint; ++i) clear_trigger(trigger_out(ctx, i));
    int_out(ctx, kCueId) = 0;
    int_out(ctx, kCueLabel) = 0;
    float_out(ctx, kLoopRatio) = 0.0f;
    float_out(ctx, kPlaybackLocation) = 0.0f;
    time_out(ctx, kPlaybackTime) = 0.0;
    zero_range(ctx, s, 0, ctx.settings->block_frames);
}

// ---- vertex data -----------------------------------------------------------------------------
constexpr OpVertex kInputs[] = {
    trigger_vertex("Play", "Play the wave player."),
    trigger_vertex("Stop", "Stop the wave player."),
    vertex("Wave Asset", "The wave asset to be real-time decoded.", AGES_AG_TYPE_BUFFER),
    time_vertex("Start Time", "Time into the wave asset to start (seek) the wave asset.", 0.0),
    float_vertex("Pitch Shift", "The pitch shift to use for the wave asset in semitones.", 0.0f),
    bool_vertex("Loop", "Whether or not to loop between the start and specified end times.", false),
    time_vertex("Loop Start", "When to start the loop.", 0.0, AGES_AG_VERTEX_ADVANCED),
    time_vertex("Loop Duration",
                "The duration of the loop when wave player is enabled for looping. A negative value will loop the "
                "whole wave asset.",
                -1.0f, AGES_AG_VERTEX_ADVANCED),
    bool_vertex("Maintain Audio Sync",
                "Force audio to seek to maintain sample accurate playback even if the source audio is latent",
                false, AGES_AG_VERTEX_CONSTRUCTOR | AGES_AG_VERTEX_ADVANCED),
};

#define AGES_WAVE_OUTPUTS                                                                                    \
    trigger_vertex("On Play", "Triggers when Play is triggered."),                                           \
    trigger_vertex("On Finished",                                                                            \
                   "Triggers when the wave played has finished playing or Stop is triggered."),              \
    trigger_vertex("On Nearly Finished",                                                                     \
                   "Triggers when the wave played has almost finished playing (the block before it "         \
                   "finishes). Allows time for logic to trigger different variations to play seamlessly."), \
    trigger_vertex("On Looped", "Triggers when the wave player has looped."),                                \
    trigger_vertex("On Cue Point", "Triggers when a wave cue point was hit during playback."),               \
    vertex("Cue Point ID", "The cue point ID that was triggered.", AGES_AG_TYPE_INT32),                      \
    vertex("Cue Point Label",                                                                                \
           "The cue point label that was triggered (if there was a label parsed in the imported .wav file).", \
           AGES_AG_TYPE_INT32),                                                                              \
    OpVertex{"Loop Percent", "Loop Ratio",                                                                   \
             "Returns the current playback location as a ratio of the loop (0-1) if looping is enabled.",    \
             AGES_AG_TYPE_FLOAT, 0, 0, 0, 0},                                                                \
    vertex("Playback Location",                                                                              \
           "Returns the absolute position of the wave playback as a ratio of wave duration (0-1).",          \
           AGES_AG_TYPE_FLOAT),                                                                              \
    vertex("Playback Time", "Returns the current absolute playback time of the wave.", AGES_AG_TYPE_TIME)

constexpr const char* kFrontLeft = "The front left channel audio output.";
constexpr const char* kFrontRight = "The front right channel audio output.";
constexpr const char* kFrontCenter = "The front center channel audio output.";
constexpr const char* kLowFrequency = "The low frequency channel audio output.";
constexpr const char* kSideLeft = "The side left channel audio output.";
constexpr const char* kSideRight = "The side right channel audio output.";
constexpr const char* kBackLeft = "The back left channel audio output.";
constexpr const char* kBackRight = "The back right channel audio output.";

constexpr OpVertex kMonoOutputs[] = {
    AGES_WAVE_OUTPUTS,
    audio_vertex("Out Mono", "The mono channel audio output."),
};
constexpr OpVertex kStereoOutputs[] = {
    AGES_WAVE_OUTPUTS,
    audio_vertex("Out Left", "The left channel audio output."),
    audio_vertex("Out Right", "The right channel audio output."),
};
constexpr OpVertex kQuadOutputs[] = {
    AGES_WAVE_OUTPUTS,
    audio_vertex("Out Front Left", kFrontLeft),
    audio_vertex("Out Front Right", kFrontRight),
    audio_vertex("Out Side Left", kSideLeft),
    audio_vertex("Out Side Right", kSideRight),
};
constexpr OpVertex kFiveOneOutputs[] = {
    AGES_WAVE_OUTPUTS,
    audio_vertex("Out Front Left", kFrontLeft),
    audio_vertex("Out Front Right", kFrontRight),
    audio_vertex("Out Front Center", kFrontCenter),
    audio_vertex("Out Low Frequency", kLowFrequency),
    audio_vertex("Out Side Left", kSideLeft),
    audio_vertex("Out Side Right", kSideRight),
};
constexpr OpVertex kSevenOneOutputs[] = {
    AGES_WAVE_OUTPUTS,
    audio_vertex("Out Front Left", kFrontLeft),
    audio_vertex("Out Front Right", kFrontRight),
    audio_vertex("Out Front Center", kFrontCenter),
    audio_vertex("Out Low Frequency", kLowFrequency),
    audio_vertex("Out Side Left", kSideLeft),
    audio_vertex("Out Side Right", kSideRight),
    audio_vertex("Out Back Left", kBackLeft),
    audio_vertex("Out Back Right", kBackRight),
};
#undef AGES_WAVE_OUTPUTS

constexpr const char* kDescription =
    "Plays a wave asset. The wave's channel configurations will be up or down mixed to match the wave players audio "
    "channel format.";

template <int32_t kOut, uint32_t kCount>
constexpr OpDesc wave_op(const char* name, const char* variant, const char* display,
                         const OpVertex (&outputs)[kCount])
{
    static_assert(kCount == kAudio + kOut, "one output per channel");
    return {name, "ages.wave.player", variant, display, "Generators", kDescription,
            1, AGES_AG_OP_SOURCE, 1, 16, kInputs, count_of(kInputs), kCount, outputs,
            wave_state_size<kOut>, wave_init<kOut>, wave_execute, wave_reset, nullptr, nullptr};
}

} // namespace

const OpDesc g_wave_ops[5] = {
    wave_op<1>("ages.wave.player.mono", "mono", "Wave Player (1.0, Mono)", kMonoOutputs),
    wave_op<2>("ages.wave.player.stereo", "stereo", "Wave Player (2.0, Stereo)", kStereoOutputs),
    wave_op<4>("ages.wave.player.quad", "quad", "Wave Player (4.0, Quad)", kQuadOutputs),
    wave_op<6>("ages.wave.player.5.1", "5.1", "Wave Player (5.1, Surround)", kFiveOneOutputs),
    wave_op<8>("ages.wave.player.7.1", "7.1", "Wave Player (7.1, Surround)", kSevenOneOutputs),
};

} // namespace gen
} // namespace ag
} // namespace ages
