// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The wave player through OpHarness: play, stop, loop, start time, pitch, the
// frames of its triggers, cue points and the buffer's use count. The test buffer
// is a ramp, so every output sample says which source frame it came from.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include <vector>

#include "src/catalog.hpp"
#include "tests/op_harness.hpp"

using namespace ages::ag;
using ages::ag::test::OpHarness;

namespace {

constexpr int kBlock = 480;
constexpr uint64_t kBuffer = 7;

typedef std::vector<int32_t> Frames;
typedef std::vector<uint64_t> Times;

bool close(double a, double b, double tolerance) { return fabs(a - b) <= tolerance; }

// Frame i of channel c is (i + 1) / 65536 + c.
std::vector<float> ramp(int frames, int channels = 1)
{
    std::vector<float> data;
    for (int i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) data.push_back((float)(i + 1) / 65536.0f + (float)c);
    return data;
}
float source(int64_t frame) { return (float)(frame + 1) / 65536.0f; }

struct Player {
    OpHarness h;
    std::vector<float> samples;

    explicit Player(int frames, const std::vector<ages_ag_cue>& cues = {}) : h("ages.wave.player.mono"),
                                                                            samples(ramp(frames))
    {
        CHECK(h.register_buffer(kBuffer, samples, 1, 48000, cues));
        h.set_buffer("Wave Asset", kBuffer);
    }
    uint32_t uses() { return h.buffers().use_count(kBuffer); }
};

void test_play_to_end()
{
    Player p(1000);
    CHECK(p.h.create());
    const std::vector<uint8_t> initial = p.h.save_state();
    CHECK(p.uses() == 0);
    p.h.trigger("Play", 0);

    p.h.run();
    CHECK(p.h.fired("On Play") == Frames{0});
    CHECK(p.h.fired("On Nearly Finished").empty());
    CHECK(p.h.fired("On Finished").empty());
    for (int i = 0; i < kBlock; ++i) CHECK(p.h.audio_out("Out Mono")[i] == source(i));
    CHECK(p.uses() == 1);
    CHECK(p.h.float_out("Playback Location") == 0.48f);
    CHECK(p.h.time_out("Playback Time") == (double)(480.0f / 48000.0f));

    p.h.run();
    CHECK(p.h.fired("On Nearly Finished") == Frames{0});
    CHECK(p.h.fired("On Finished").empty());

    p.h.run();
    CHECK(p.h.fired("On Finished") == Frames{39});
    CHECK(p.h.audio_out("Out Mono")[39] == source(999));
    CHECK(p.h.audio_out("Out Mono")[40] == 0.0f);
    CHECK(p.uses() == 0);

    p.h.run();
    CHECK(p.h.fired("On Finished").empty());
    for (int i = 0; i < kBlock; ++i) CHECK(p.h.audio_out("Out Mono")[i] == 0.0f);

    p.h.reset();
    CHECK(p.h.save_state() == initial);
}

void test_trigger_frames()
{
    Player p(4000);
    CHECK(p.h.create());
    p.h.trigger("Play", 100);
    p.h.run();
    CHECK(p.h.audio_out("Out Mono")[99] == 0.0f);
    CHECK(p.h.audio_out("Out Mono")[100] == source(0));
    CHECK(p.h.audio_out("Out Mono")[479] == source(379));

    p.h.trigger("Stop", 200);
    p.h.run();
    CHECK(p.h.fired("On Finished") == Frames{200});
    CHECK(p.h.audio_out("Out Mono")[199] == source(579));
    CHECK(p.h.audio_out("Out Mono")[200] == 0.0f);
    CHECK(p.uses() == 0);

    // A trigger on the last frame still renders that frame.
    p.h.trigger("Play", 479);
    p.h.run();
    CHECK(p.h.audio_out("Out Mono")[479] == source(0));
    CHECK(p.uses() == 1);
    p.h.reset();
    CHECK(p.uses() == 0);
}

void test_start_time_and_missing_buffer()
{
    Player p(4000);
    p.h.set_time("Start Time", 0.01);
    CHECK(p.h.create());
    p.h.trigger("Play", 0);
    p.h.run();
    CHECK(p.h.audio_out("Out Mono")[0] == source(480));
    CHECK(p.uses() == 1);

    // An unknown id: On Finished at once, and the old buffer is given back.
    p.h.set_buffer("Wave Asset", 99);
    p.h.trigger("Play", 10);
    p.h.run();
    CHECK(p.h.fired("On Finished") == Frames{10});
    CHECK(p.h.audio_out("Out Mono")[10] == 0.0f);
    CHECK(p.uses() == 0);
}

void test_loop()
{
    Player p(4800); // 0.1 s
    p.h.set_bool("Loop", true);
    p.h.set_time("Loop Duration", 0.065); // 3120 frames
    CHECK(p.h.create());
    p.h.trigger("Play", 0);
    std::vector<float> out;
    Times looped;
    for (int block = 0; block < 20; ++block) {
        p.h.run();
        for (int32_t f : p.h.fired("On Looped")) looped.push_back((uint64_t)(block * kBlock + f));
        CHECK(p.h.fired("On Finished").empty());
        const float* a = p.h.audio_out("Out Mono");
        out.insert(out.end(), a, a + kBlock);
    }
    for (size_t i = 0; i < out.size(); ++i) CHECK(out[i] == source((int64_t)(i % 3120)));
    // The last frame of the region when the block straddles it (5.9), the first
    // frame of the block when the region ends on a block boundary.
    CHECK(looped == (Times{3119, 6240, 9359}));
    CHECK(close(p.h.float_out("Loop Percent"), (9600 - 3 * 3120) / 3120.0, 1e-6));
}

void test_pitch()
{
    { // an octave up
        Player p(1000);
        p.h.set_float("Pitch Shift", 12.0f);
        CHECK(p.h.create());
        p.h.trigger("Play", 0);
        p.h.run();
        for (int i = 0; i < kBlock; ++i) CHECK(close(p.h.audio_out("Out Mono")[i], source(2 * i), 1e-6));
        CHECK(p.h.fired("On Nearly Finished") == Frames{0});
        p.h.run();
        CHECK(p.h.fired("On Finished") == Frames{19});
        for (int i = 0; i < 20; ++i) CHECK(close(p.h.audio_out("Out Mono")[i], source(960 + 2 * i), 1e-6));
        CHECK(p.h.audio_out("Out Mono")[20] == 0.0f);
        CHECK(p.uses() == 0);
    }
    { // an octave down, across many blocks and a save/load
        Player p(8000);
        p.h.set_float("Pitch Shift", -12.0f);
        CHECK(p.h.create());
        p.h.trigger("Play", 0);
        const std::vector<float> first = p.h.run_audio("Out Mono", 4);
        for (size_t i = 0; i < first.size(); ++i) CHECK(close(first[i], source(0) + (double)i / 2 / 65536.0, 1e-6));
        const std::vector<uint8_t> middle = p.h.save_state();
        const std::vector<float> rest = p.h.run_audio("Out Mono", 4);
        p.h.load_state(middle);
        CHECK(p.h.run_audio("Out Mono", 4) == rest);
        for (size_t i = 0; i < rest.size(); ++i)
            CHECK(close(rest[i], source(0) + (double)(i + first.size()) / 2 / 65536.0, 1e-6));
    }
}

void test_cues()
{
    const std::vector<ages_ag_cue> cues = {{700, 0, 22, 222}, {100, 0, 11, 111}};
    Player p(2000, cues);
    CHECK(p.h.create());
    p.h.trigger("Play", 0);
    p.h.run();
    CHECK(p.h.fired("On Cue Point") == Frames{100});
    CHECK(p.h.int_out("Cue Point ID") == 11);
    CHECK(p.h.int_out("Cue Point Label") == 111);
    p.h.run();
    CHECK(p.h.fired("On Cue Point") == Frames{220});
    CHECK(p.h.int_out("Cue Point ID") == 22);
    CHECK(p.h.int_out("Cue Point Label") == 222);
}

void test_channels()
{
    OpHarness h("ages.wave.player.stereo");
    const std::vector<float> data = ramp(1000, 2);
    CHECK(h.register_buffer(kBuffer, data, 2, 48000));
    h.set_buffer("Wave Asset", kBuffer);
    CHECK(h.create());
    h.trigger("Play", 0);
    h.run();
    for (int i = 0; i < kBlock; ++i) {
        CHECK(h.audio_out("Out Left")[i] == source(i));
        CHECK(h.audio_out("Out Right")[i] == source(i) + 1.0f);
    }

    // Mono into the two front channels of the larger layouts.
    for (const char* name : {"ages.wave.player.quad", "ages.wave.player.5.1", "ages.wave.player.7.1"}) {
        OpHarness wide(name);
        const std::vector<float> mono = ramp(1000);
        CHECK(wide.register_buffer(kBuffer, mono, 1, 48000));
        wide.set_buffer("Wave Asset", kBuffer);
        CHECK(wide.create());
        wide.trigger("Play", 0);
        wide.run();
        double power = 0.0;
        for (uint32_t i = 0; i < 4; ++i) power += fabs(wide.audio_out("Out Front Left")[i]);
        power += fabs(wide.audio_out("Out Front Right")[3]);
        CHECK(power > 0.0);
    }
}

} // namespace

int main()
{
    TestHost host;
    CHECK(catalog_self_check(ages::Host(&host.api)));
    test_play_to_end();
    test_trigger_frames();
    test_start_time_and_missing_buffer();
    test_loop();
    test_pitch();
    test_cues();
    test_channels();
    printf("AGES-PASS ops gen wave\n");
    return 0;
}
