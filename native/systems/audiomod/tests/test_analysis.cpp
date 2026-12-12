// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Meter, pitch, LKFS, spectrum and onset on synthetic signals.
#include <math.h>

#include <vector>

#include "tests/am_fixture.hpp"

int main()
{
    Plugin p;
    ages_am_analyzer_desc desc = {};
    desc.size = sizeof desc;
    desc.version = 1;
    desc.kind = AGES_AM_ANALYZER_METER;
    desc.mode = AGES_AM_METER_PEAK;
    desc.channels = 1;
    desc.sample_rate = 48000;
    ages_am_analyzer meter = {};
    CHECK(p.api->analyzer_create(p.ctx, &desc, &meter) == AGES_OK);
    const std::vector<float> half(960, 0.5f);
    CHECK(p.api->analyzer_push(p.ctx, meter, half.data(), 960u) == AGES_OK);
    ages_am_analysis_info info = {};
    float values[8] = {};
    CHECK(p.api->analyzer_read(p.ctx, meter, &info, values, 8u) == AGES_OK);
    CHECK(info.rows == 2 && info.stride == 4 && info.sequence == 2);
    CHECK_NEAR(values[0], 0.5f, 1e-5); /* attack 0: the envelope follows at once */
    CHECK_NEAR(values[4], 0.5f, 1e-5);
    CHECK(p.api->analyzer_destroy(p.ctx, meter) == AGES_OK);
    CHECK(p.api->analyzer_push(p.ctx, meter, half.data(), 960u) == AGES_ERR_INVALID_HANDLE);

    desc.kind = AGES_AM_ANALYZER_PITCH;
    desc.mode = 0;
    std::vector<float> sine(48000);
    for (size_t i = 0; i < sine.size(); ++i) sine[i] = float(sin(6.283185307179586 * 440.0 * double(i) / 48000.0));
    ages_am_offline_info offline = {};
    CHECK(p.api->analyze_offline(p.ctx, &desc, sine.data(), sine.size(), nullptr, 0, &offline) ==
          AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(offline.entries > 0 && offline.stride == 2 && offline.rows == 1);
    std::vector<float> pitches(size_t(offline.values_needed));
    CHECK(p.api->analyze_offline(p.ctx, &desc, sine.data(), sine.size(), pitches.data(), pitches.size(), &offline) ==
          AGES_OK);
    CHECK_NEAR(pitches[0], 440.0f, 1.0);
    CHECK(pitches[1] > 0.9f);

    desc.kind = AGES_AM_ANALYZER_LKFS; /* BS.1770: a full scale 997 Hz sine is -3.01 LKFS */
    std::vector<float> tone(96000);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = float(sin(6.283185307179586 * 997.0 * double(i) / 48000.0));
    std::vector<float> rows(7 * 64);
    CHECK(p.api->analyze_offline(p.ctx, &desc, tone.data(), tone.size(), rows.data(), rows.size(), &offline) == AGES_OK);
    CHECK(offline.entries > 0 && offline.stride == 7);
    CHECK_NEAR(rows[1], -3.01f, 0.2);

    desc.kind = AGES_AM_ANALYZER_SPECTRUM; /* 3000 Hz is bin 32 of 512 at 48 kHz */
    desc.mode = AGES_AM_SCALE_LINEAR;
    std::vector<float> high(960);
    for (size_t i = 0; i < high.size(); ++i) high[i] = float(sin(6.283185307179586 * 3000.0 * double(i) / 48000.0));
    ages_am_analyzer spectrum = {};
    CHECK(p.api->analyzer_create(p.ctx, &desc, &spectrum) == AGES_OK);
    CHECK(p.api->analyzer_push(p.ctx, spectrum, high.data(), 960u) == AGES_OK);
    std::vector<float> bins(257);
    CHECK(p.api->analyzer_read(p.ctx, spectrum, &info, bins.data(), 257u) == AGES_OK);
    CHECK(info.rows == 257 && info.stride == 1);
    CHECK_NEAR(bins[32], 128.0f, 1.0); /* |N / 2|^2 / N */
    CHECK(bins[100] < 1.e-3f);

    desc.kind = AGES_AM_ANALYZER_ONSET; /* silence, then a tone from 0.5 s */
    std::vector<float> burst(48000, 0.0f);
    for (size_t i = 24000; i < burst.size(); ++i) burst[i] = float(0.8 * sin(6.283185307179586 * 1000.0 * double(i) / 48000.0));
    std::vector<float> onsets(2 * 128);
    CHECK(p.api->analyze_offline(p.ctx, &desc, burst.data(), burst.size(), onsets.data(), onsets.size(), &offline) ==
          AGES_OK);
    bool found = false;
    for (uint32_t i = 0; i < offline.entries; ++i)
        if (onsets[2 * i + 1] > 0.5f && fabs(offline.first_time + i * offline.entry_seconds - 0.5) < 0.05) found = true;
    CHECK(found);
    return 0;
}
