// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One thread renders while the control thread posts commands, updates graphs live,
// collects, creates and destroys other instances and registers buffers. Run under
// TSan to find races.
#include <atomic>
#include <thread>

#include "tests/control_graph.hpp"
#include "tests/fx_graph.hpp"

using namespace ages::ag;
using namespace ages::ag::test;

int main()
{
    Plugin p;
    CHECK(p.register_graph(1, fx_graph()) == AGES_OK);
    CHECK(p.register_graph(2, control_graph(1.5f)) == AGES_OK);
    constexpr uint32_t kVoices = 8, kFrames = 256;
    std::vector<ages_ag_instance> voices;
    for (uint32_t k = 0; k < kVoices; ++k) voices.push_back(p.create(1 + k % 2, 64, AGES_AG_INSTANCE_PLAY));

    std::atomic<bool> stop{false};
    std::atomic<uint32_t> calls{0};
    std::thread audio([&] {
        std::vector<float> out(kVoices * kFrames * 2);
        std::vector<ages_ag_event> events(kVoices * 32);
        ages_ag_render_item items[kVoices];
        ages_ag_render_packet packet = {};
        packet.size = sizeof packet;
        packet.version = AGES_AG_RENDER_PACKET_VERSION;
        packet.items = items;
        packet.events = events.data();
        packet.item_count = kVoices;
        packet.frames = kFrames;
        packet.events_per_item = 32;
        while (!stop.load(std::memory_order_relaxed)) {
            for (uint32_t k = 0; k < kVoices; ++k)
                items[k] = ages_ag_render_item{voices[k], &out[k * kFrames * 2], 2,
                                               AGES_AG_RENDER_METER | AGES_AG_RENDER_VALUES, 0, 0, 0, 0};
            CHECK(p.api->render_range(p.ctx, &packet, 0, kVoices) == AGES_OK);
            calls.fetch_add(1, std::memory_order_relaxed);
        }
    });

    float frames[64] = {};
    ages_ag_buffer_desc buffer = {};
    buffer.size = sizeof buffer;
    buffer.version = 1;
    buffer.frames = frames;
    buffer.frame_count = 64;
    buffer.channels = 1;
    buffer.sample_rate = 48000;
    buffer.format = AGES_AG_PCM_F32;

    for (uint32_t round = 0; round < 600 || calls.load(std::memory_order_relaxed) < 100; ++round) {
        const uint32_t k = round % kVoices;
        ages_ag_instance_info info = {};
        info.size = sizeof info;
        info.version = AGES_AG_INSTANCE_INFO_VERSION;
        CHECK(p.api->instance_info(p.ctx, voices[k], &info) == AGES_OK);
        ages_ag_command c = k % 2 ? command(voices[k], AGES_AG_CMD_TRIGGER, kGo, info.frames_rendered + 100)
                                  : command(voices[k], AGES_AG_CMD_SET, kFxCutoff, 0, float_bits(900.0f),
                                            AGES_AG_TYPE_FLOAT);
        const ages_result posted = p.api->instance_post(p.ctx, &c, 1);
        CHECK(posted == AGES_OK || posted == AGES_ERR_BUFFER_TOO_SMALL);
        if (round % 13 == 5)
            CHECK(p.register_graph(1, round % 26 == 5 ? fx_graph(900.0f, false) : fx_graph(),
                                   AGES_AG_REGISTER_LIVE_UPDATE) == AGES_OK);
        if (round % 17 == 3)
            CHECK(p.register_graph(2, control_graph((float)(round % 5)), AGES_AG_REGISTER_LIVE_UPDATE) == AGES_OK);
        const ages_ag_instance other = p.create(2, 64, 0);
        CHECK(p.api->instance_destroy(p.ctx, other) == AGES_OK);
        CHECK(p.api->buffer_register(p.ctx, 100 + round % 7, &buffer) == AGES_OK);
        CHECK(p.api->buffer_unregister(p.ctx, 100 + round % 7) == AGES_OK);
        CHECK(p.api->collect(p.ctx, nullptr) == AGES_OK);
        std::this_thread::yield();
    }
    stop.store(true);
    audio.join();
    for (const ages_ag_instance i : voices) CHECK(p.api->instance_destroy(p.ctx, i) == AGES_OK);
    return 0;
}
