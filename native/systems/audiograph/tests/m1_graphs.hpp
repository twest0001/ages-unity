// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The three M1 sample graphs and the recipe of their golden renders. The graph
// compiler on the editor side reproduces these blobs byte for byte, so the call order
// matters: graph inputs (default literal, then the input), nodes (the node, then its
// bindings in catalogue order), variables, graph outputs, order edges.
#ifndef AGES_AG_TESTS_M1_GRAPHS_HPP
#define AGES_AG_TESTS_M1_GRAPHS_HPP

#include <stdint.h>
#include <string.h>

#include "tests/plugin_fixture.hpp"

namespace ages {
namespace ag {
namespace test {

constexpr uint32_t kM1SampleRate = 48000;
constexpr uint32_t kM1BlockFrames = 480;
constexpr uint32_t kM1Channels = 2;
constexpr uint32_t kM1Frames = 480000; // ten seconds
constexpr uint32_t kM1CallFrames = 1024;
constexpr uint64_t kM1ClickBuffer = 1;
constexpr uint32_t kM1Footsteps = 16;
constexpr uint32_t kM1FootstepSpacing = 24000;

// Sine and saw into a mixer, gated by an envelope that a clock retriggers, filtered,
// into a plate reverb.
inline std::vector<uint8_t> synth_pad_graph()
{
    BlobBuilder b;
    const uint32_t play = b.add_input("Play", AGES_AG_TYPE_TRIGGER, AGES_AG_ROLE_PLAY);
    const uint32_t cutoff_default = b.lit_float(800.0f);
    const uint32_t cutoff = b.add_input("Cutoff", AGES_AG_TYPE_FLOAT, AGES_AG_ROLE_NONE, cutoff_default);

    const uint32_t clock = b.add_node("ages.trigger.repeat", "clock");
    b.bind_input(clock, "Start", play);
    b.set_time(clock, "Period", 0.5);
    b.set_uid(clock, 1);
    const uint32_t sine = b.add_node("ages.osc.sine.audio", "sine");
    b.set_float(sine, "Frequency", 220.0f);
    b.set_uid(sine, 2);
    const uint32_t saw = b.add_node("ages.osc.saw.audio", "saw");
    b.set_float(saw, "Frequency", 110.5f);
    b.set_uid(saw, 3);
    const uint32_t mix = b.add_node("ages.mix.mixer.mono.2", "mix");
    b.edge(mix, "In 0", sine, "Audio");
    b.set_float(mix, "Gain 0", 0.5f);
    b.edge(mix, "In 1", saw, "Audio");
    b.set_float(mix, "Gain 1", 0.3f);
    b.set_uid(mix, 4);
    const uint32_t envelope = b.add_node("ages.env.adsr.audio", "envelope");
    b.edge(envelope, "Trigger Attack", clock, "RepeatOut");
    b.set_time(envelope, "Attack Time", 0.01);
    b.set_time(envelope, "Decay Time", 0.4);
    b.set_float(envelope, "Sustain Level", 0.0f);
    b.set_time(envelope, "Release Time", 0.1);
    b.set_uid(envelope, 5);
    const uint32_t gate = b.add_node("ages.math.mul.audio", "gate");
    b.edge(gate, "PrimaryOperand", mix, "Out");
    b.edge(gate, "AdditionalOperands", envelope, "Out Envelope");
    b.set_uid(gate, 6);
    const uint32_t filter = b.add_node("ages.filter.biquad", "filter");
    b.edge(filter, "In", gate, "Out");
    b.bind_input(filter, "Cutoff Frequency", cutoff);
    b.set_uid(filter, 7);
    const uint32_t reverb = b.add_node("ages.reverb.plate", "reverb");
    b.edge(reverb, "In Left", filter, "Out");
    b.edge(reverb, "In Right", filter, "Out");
    b.set_float(reverb, "Dry Level", 0.7f);
    b.set_float(reverb, "Wet Level", 0.3f);
    b.set_uid(reverb, 8);

    b.output_from_node(b.add_output("Out Left", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0), reverb, "Out Left");
    b.output_from_node(b.add_output("Out Right", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0 + 1), reverb,
                       "Out Right");
    b.layout(AGES_AG_LAYOUT_STEREO);
    return b.finish();
}

// One step: a random pitch, then the wave player over a click; finishes with it.
inline std::vector<uint8_t> footsteps_graph()
{
    BlobBuilder b;
    const uint32_t play = b.add_input("Play", AGES_AG_TYPE_TRIGGER, AGES_AG_ROLE_PLAY);

    const uint32_t pitch = b.add_node("ages.random.get.float", "pitch");
    b.bind_input(pitch, "Next", play);
    b.set_float(pitch, "Min", -4.0f);
    b.set_float(pitch, "Max", 4.0f);
    b.set_uid(pitch, 1);
    const uint32_t player = b.add_node("ages.wave.player.mono", "player");
    b.edge(player, "Play", pitch, "On Next");
    b.set_buffer(player, "Wave Asset", kM1ClickBuffer);
    b.edge(player, "Pitch Shift", pitch, "Value");
    b.set_uid(player, 2);

    b.output_from_node(b.add_output("Out Mono", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0), player, "Out Mono");
    b.output_from_node(b.add_output("Finished", AGES_AG_TYPE_TRIGGER, AGES_AG_ROLE_FINISHED), player, "On Finished");
    b.layout(AGES_AG_LAYOUT_MONO);
    return b.finish();
}

// A low saw fed into an echo that loops back through a variable.
inline std::vector<uint8_t> drone_graph()
{
    BlobBuilder b;
    b.add_input("Play", AGES_AG_TYPE_TRIGGER, AGES_AG_ROLE_PLAY);
    const uint32_t cutoff_default = b.lit_float(700.0f);
    const uint32_t cutoff = b.add_input("Cutoff", AGES_AG_TYPE_FLOAT, AGES_AG_ROLE_NONE, cutoff_default);

    const uint32_t read = b.add_node("ages.var.get_delayed.audio", "echo_read");
    b.config(read, b.lit_int(0));
    b.set_uid(read, 1);
    const uint32_t osc = b.add_node("ages.osc.saw.audio", "osc");
    b.set_float(osc, "Frequency", 55.0f);
    b.set_uid(osc, 2);
    const uint32_t mix = b.add_node("ages.mix.mixer.mono.2", "mix");
    b.edge(mix, "In 0", osc, "Audio");
    b.set_float(mix, "Gain 0", 0.25f);
    b.edge(mix, "In 1", read, "Value");
    b.set_float(mix, "Gain 1", 0.6f);
    b.set_uid(mix, 3);
    const uint32_t echo = b.add_node("ages.delay.delay", "echo");
    b.edge(echo, "In", mix, "Out");
    b.set_time(echo, "Delay Time", 0.17);
    b.set_float(echo, "Dry Level", 0.0f);
    b.set_float(echo, "Wet Level", 1.0f);
    b.set_time(echo, "Max Delay Time", 0.5);
    b.set_uid(echo, 4);
    const uint32_t tone = b.add_node("ages.filter.biquad", "tone");
    b.edge(tone, "In", echo, "Out");
    b.bind_input(tone, "Cutoff Frequency", cutoff);
    b.set_uid(tone, 5);
    const uint32_t write = b.add_node("ages.var.set.audio", "echo_write");
    b.config(write, b.lit_int(0));
    b.edge(write, "Value", tone, "Out");
    b.set_uid(write, 6);
    b.add_variable(AGES_AG_TYPE_AUDIO);

    b.output_from_node(b.add_output("Out Mono", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0), mix, "Out");
    b.layout(AGES_AG_LAYOUT_MONO);
    b.order(read, write); // the compiler states Get Delayed before Set
    return b.finish();
}

// The click the footsteps play: decaying noise from integer arithmetic.
struct Click {
    float frames[2400];
    Click()
    {
        uint32_t s = 12345;
        for (int32_t n = 0; n < 2400; ++n) {
            s = s * 1103515245u + 12345u;
            const int32_t r = (int32_t)((s >> 16) & 0x7FFF) - 16384;
            const int64_t w = 2400 - n;
            frames[n] = (float)(int32_t)((int64_t)r * w * w / 5760000) / 32768.0f;
        }
    }
};

inline void register_click(Plugin& p, const Click& click)
{
    ages_ag_buffer_desc d = {};
    d.size = sizeof d;
    d.version = 1;
    d.frames = click.frames;
    d.frame_count = 2400;
    d.channels = 1;
    d.sample_rate = kM1SampleRate;
    d.format = AGES_AG_PCM_F32;
    CHECK(p.api->buffer_register(p.ctx, kM1ClickBuffer, &d) == AGES_OK);
}

inline void post(Plugin& p, ages_ag_instance i, int32_t kind, uint32_t index, uint64_t at, float value = 0.0f)
{
    ages_ag_command c = {};
    c.instance = i;
    c.kind = kind;
    c.index = index;
    c.at_frame = at;
    if (kind == AGES_AG_CMD_SET) {
        uint32_t bits;
        memcpy(&bits, &value, 4);
        c.bits = bits;
        c.type = AGES_AG_TYPE_FLOAT;
    }
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
}

struct M1Case {
    const char* name;
    std::vector<uint8_t> (*graph)();
};
constexpr M1Case kM1Cases[] = {
    {"synth_pad", synth_pad_graph}, {"footsteps", footsteps_graph}, {"drone", drone_graph}};

// The golden render of kM1Cases[which]: `frames` stereo frames (the first of the
// kM1Frames the hash covers), interleaved, in calls of `call` frames. The output does
// not depend on `call`.
inline std::vector<float> render_m1(uint32_t which, uint32_t call = kM1CallFrames, uint32_t frames = kM1Frames)
{
    const Click click;
    Plugin p;
    register_click(p, click);
    CHECK(p.register_graph(1, kM1Cases[which].graph()) == AGES_OK);
    std::vector<ages_ag_instance> instances;
    const bool footsteps = which == 1;
    for (uint32_t k = 0; k < (footsteps ? kM1Footsteps : 1u); ++k) {
        instances.push_back(p.create(1, kM1BlockFrames, footsteps ? 0 : AGES_AG_INSTANCE_PLAY, kM1SampleRate, k + 1));
        if (footsteps) post(p, instances[k], AGES_AG_CMD_TRIGGER, 0, (uint64_t)kM1FootstepSpacing * k);
    }
    if (which == 0) {
        const uint32_t kCutoff = 1;
        post(p, instances[0], AGES_AG_CMD_SET, kCutoff, 0, 800.0f);
        post(p, instances[0], AGES_AG_CMD_SET, kCutoff, 160000, 2000.0f);
        post(p, instances[0], AGES_AG_CMD_SET, kCutoff, 320000, 6000.0f);
    }
    std::vector<float> out((size_t)frames * kM1Channels, 0.0f);
    for (uint32_t at = 0; at < frames; at += call) {
        const uint32_t n = frames - at < call ? frames - at : call;
        for (const ages_ag_instance i : instances) {
            const ages_ag_render_item item = p.render(i, out.data() + (size_t)at * kM1Channels, n, kM1Channels,
                                                      nullptr, 0, footsteps ? AGES_AG_RENDER_MIX : 0);
            CHECK(item.status >= 0);
        }
    }
    return out;
}

} // namespace test
} // namespace ag
} // namespace ages

#endif
