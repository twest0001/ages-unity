// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Render time of 64 voices of the M1 synth pad at 48 kHz, per 1024-frame callback.
// Over the 2 ms target it prints a warning; it never fails on time.
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <chrono>

#include "tests/m1_graphs.hpp"

using namespace ages::ag;
using namespace ages::ag::test;

namespace {

double now_us()
{
    using namespace std::chrono;
    return duration<double, std::micro>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

int main()
{
    constexpr uint32_t kVoices = 64, kFrames = 1024, kCallbacks = 200;
    Plugin p;
    CHECK(p.register_graph(1, synth_pad_graph()) == AGES_OK);
    std::vector<float> out(kFrames * 2);
    ages_ag_render_item items[kVoices] = {};
    for (uint32_t k = 0; k < kVoices; ++k) {
        items[k].instance = p.create(1, 0, AGES_AG_INSTANCE_PLAY, 48000, k + 1);
        items[k].out = out.data();
        items[k].out_channels = 2;
        items[k].flags = AGES_AG_RENDER_MIX;
    }
    ages_ag_render_packet packet = {};
    packet.size = sizeof packet;
    packet.version = AGES_AG_RENDER_PACKET_VERSION;
    packet.items = items;
    packet.item_count = kVoices;
    packet.frames = kFrames;

    double total = 0.0, worst = 0.0;
    std::vector<double> times;
    uint64_t hash = 1469598103934665603ull;
    for (uint32_t c = 0; c < kCallbacks; ++c) {
        for (float& x : out) x = 0.0f;
        const double begin = now_us();
        CHECK(p.api->render_range(p.ctx, &packet, 0, kVoices) == AGES_OK);
        const double took = now_us() - begin;
        total += took;
        times.push_back(took);
        for (float x : out) {   // FNV-1a of the mixed output: speed work must not change it
            uint32_t bits;
            memcpy(&bits, &x, 4);
            for (int k = 0; k < 4; ++k) hash = (hash ^ ((bits >> (8 * k)) & 0xFF)) * 1099511628211ull;
        }
        if (took > worst) worst = took;
    }
    const double first = times[0];
    std::sort(times.begin(), times.end());
    printf("bench_render: %u voices, %u-frame callbacks: mean %.0f us, median %.0f, p99 %.0f, worst %.0f us, "
           "first %.0f us (callback period 21333 us), output %016llx\n",
           kVoices, kFrames, total / kCallbacks, times[kCallbacks / 2], times[kCallbacks * 99 / 100], worst, first,
           (unsigned long long)hash);
    // The 2 ms target is a warning, not a failure (DESIGN section 15, known gap 1).
    if (total / kCallbacks > 2000.0)
        printf("WARNING: audiograph bench_render mean %.3f ms is over the 2 ms target\n", total / kCallbacks / 1000.0);
    for (uint32_t k = 0; k < kVoices; ++k) CHECK(p.api->instance_destroy(p.ctx, items[k].instance) == AGES_OK);
    return 0;
}
