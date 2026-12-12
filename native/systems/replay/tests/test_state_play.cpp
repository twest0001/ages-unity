// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_state_play.cpp - hot-swap: with the context saved, torn down and loaded again at 20
// points (also in the middle of seeks), four players give the same samples, changes and events
// as without; damaged player chunks fail cleanly (AGES own code, MIT).
#include "player_world.hpp"
#include "replay_internal.hpp"

namespace {

using namespace pw;

static const uint32_t kSteps = 600;

ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size) {
    std::vector<uint8_t>* out = static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* b = static_cast<const uint8_t*>(data);
    out->insert(out->end(), b, b + size);
    return AGES_OK;
}

std::vector<uint8_t> save(Lib& lib) {
    std::vector<uint8_t> blob;
    const ages_writer w = { &blob, blob_write };
    T_CHECK_OK(lib.desc->state_save(lib.ctx, &w));
    return blob;
}

bool sample(Lib& lib, const World& w, ages_replay_player p, uint64_t* h) {
    const ages_replay_player_state st = player_state(lib, p);
    const std::vector<Rec>& objs = w.shadow[frame_of(us_of(st.time_s))];
    PW_REQUIRE(st.live_objects == objs.size());
    *h = fnv(&st.live_objects, 4);
    for (const Rec& r : objs) {
        uint32_t slot = 0;
        PW_REQUIRE(lib.api->find_slot(lib.ctx, p, r.key, &slot) == AGES_OK);
        *h = fnv(&slot, 4, *h); // slots survive the swap
        ages_transform t;
        ages_view view = {};
        view.data = &t;
        view.stride = sizeof t;
        view.count = 1;
        PW_REQUIRE(lib.api->sample_channel(lib.ctx, p, r.cls, kChTr, &slot, 1, &view) == AGES_OK);
        float f[10];
        floats_of(t, f);
        *h = fnv(f, sizeof f, *h);
        uint8_t v[kTextMax];
        uint32_t n = 0;
        PW_REQUIRE(lib.api->read_value(lib.ctx, p, slot, kChData, v, sizeof v, &n) == AGES_OK);
        *h = fnv(v, n, *h);
        if (r.cls != 0) continue;
        PW_REQUIRE(lib.api->read_value(lib.ctx, p, slot, kChText, v, sizeof v, &n) == AGES_OK);
        *h = fnv(v, n, *h);
    }
    return true;
}

uint64_t outputs(Lib& lib, const World& w, ages_replay_player p) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (const ages_replay_change& c : changes_of(lib, p)) {
        const uint64_t v[5] = { c.key, c.kind, c.slot, c.class_index, c.channel_mask };
        h = fnv(v, sizeof v, h);
    }
    std::vector<Delivered> ev;
    T_CHECK(events_of(lib, p, w, ev));
    for (const Delivered& e : ev) {
        h = fnv(&e.serial, 4, h);
        h = fnv(&e.flags, 4, h);
    }
    return h;
}

void serve(Lib& lib, ages_replay_player p, const std::vector<uint8_t>& file) {
    for (int round = 0; round < 8; ++round) {
        uint32_t n = 0;
        lib.api->get_requests(lib.ctx, p, nullptr, 0, &n);
        if (!n) return;
        std::vector<ages_replay_read_request> req(n);
        T_CHECK_OK(lib.api->get_requests(lib.ctx, p, req.data(), n, &n));
        for (const ages_replay_read_request& q : req) {
            const uint64_t have = q.offset < file.size() ? file.size() - q.offset : 0;
            static const uint8_t none = 0;
            T_CHECK_OK(lib.api->provide(lib.ctx, p, q.id, have ? file.data() + q.offset : &none,
                                        have < q.size ? have : q.size));
        }
    }
}

enum { kCopied, kBorrowed, kPulled, kAttached, kPlayers };

struct Run {
    Lib lib;
    World file, live;
    ages_replay_player p[kPlayers] = {};
    std::vector<uint64_t> trace;
    uint32_t swaps = 0, mid_seek = 0;

    static Config file_config() {
        Config c;
        c.objects = 100;
        c.frames = 900;
        return c;
    }
    static Config live_config() {
        Config c;
        c.objects = 60;
        c.frames = 90 + kSteps;
        c.ring_seconds = 8;
        c.seed = 2;
        return c;
    }
    Run() : file(lib, file_config()), live(lib, live_config()) {}

    const World& world(int i) const { return i == kAttached ? live : file; }

    bool create() {
        lib.open();
        file.record();
        PW_REQUIRE(lib.api->destroy_recorder(lib.ctx, file.rec) == AGES_OK);
        live.create();
        for (int i = 0; i < 90; ++i) {
            live.step();
            live.drain();
        }
        for (int i = 0; i < kPlayers; ++i) {
            ages_replay_player_desc d = player_desc(i == kPulled ? AGES_REPLAY_SOURCE_REQUESTS
                                                    : i == kAttached ? AGES_REPLAY_SOURCE_RECORDER
                                                                     : AGES_REPLAY_SOURCE_MEMORY);
            if (i == kCopied) d.max_fast_forward_ms = 1e-6; // every seek takes several calls
            if (i == kBorrowed) d.flags = AGES_REPLAY_PLAYF_LOOP;
            if (i == kAttached) d.recorder = live.rec;
            PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &p[i]) == AGES_OK);
        }
        PW_REQUIRE(lib.api->set_source_memory(lib.ctx, p[kCopied], file.file.data(), file.file.size(),
                                              AGES_REPLAY_MEMF_COPY) == AGES_OK);
        PW_REQUIRE(lib.api->set_source_memory(lib.ctx, p[kBorrowed], file.file.data(), file.file.size(), 0) ==
                   AGES_OK);
        for (int i = 0; i < kPlayers; ++i) {
            ages_result r = AGES_REPLAY_PENDING;
            for (int k = 0; r == AGES_REPLAY_PENDING && k < 100000; ++k) {
                if (i == kPulled) serve(lib, p[i], file.file);
                r = i == kAttached ? lib.api->jump_to_live(lib.ctx, p[i]) : lib.api->advance(lib.ctx, p[i], 0.0);
            }
            PW_REQUIRE(r == AGES_OK);
        }
        return true;
    }

    // Save, tear down, load. Players with the data at hand look as before at once.
    bool swap() {
        ++swaps;
        uint64_t before[kPlayers] = {};
        for (int i : { kCopied, kAttached }) PW_REQUIRE(sample(lib, world(i), p[i], &before[i]));
        const bool seeking = player_state(lib, p[kCopied]).state == AGES_REPLAY_PSTATE_SEEKING;
        mid_seek += seeking;
        const std::vector<uint8_t> blob = save(lib);
        lib.close();
        PW_REQUIRE(test_host_live_bytes() == 0);
        lib.open();
        PW_REQUIRE(lib.desc->state_load(lib.ctx, blob.data(), blob.size()) == AGES_OK);
        PW_REQUIRE(player_state(lib, p[kBorrowed]).state == AGES_REPLAY_PSTATE_NO_SOURCE);
        PW_REQUIRE(lib.api->set_source_memory(lib.ctx, p[kBorrowed], file.file.data(), file.file.size(), 0) ==
                   AGES_OK);
        for (int i : { kCopied, kAttached }) {
            uint64_t after = 0;
            PW_REQUIRE(sample(lib, world(i), p[i], &after));
            PW_REQUIRE(after == before[i]);
            PW_REQUIRE(changes_of(lib, p[i]).empty());
        }
        if (seeking) PW_REQUIRE(player_state(lib, p[kCopied]).state == AGES_REPLAY_PSTATE_SEEKING);
        return true;
    }

    bool run(bool swapping) {
        PW_REQUIRE(create());
        Rng script(17);
        for (uint32_t step = 0; step < kSteps; ++step) {
            live.step();
            live.drain();
            const bool swap_now = step % 30 == 7 && swaps < 20;
            const bool seek_now = (step % 60 == 7) || script.below(40) == 0;
            const double target = script.below(29000) / 1000.0;
            if (seek_now) {
                ages_result r = lib.api->seek(lib.ctx, p[kCopied], target);
                if (swapping && swap_now) {
                    PW_REQUIRE(r == AGES_REPLAY_PENDING);
                    PW_REQUIRE(swap());
                    r = AGES_REPLAY_PENDING;
                }
                for (int k = 0; r == AGES_REPLAY_PENDING && k < 100000; ++k)
                    r = lib.api->advance(lib.ctx, p[kCopied], 0.0);
                PW_REQUIRE(r == AGES_OK);
                trace.push_back(outputs(lib, file, p[kCopied]));
                const ages_result other = lib.api->seek(lib.ctx, p[kBorrowed], target);
                PW_REQUIRE(other == AGES_OK);
                trace.push_back(outputs(lib, file, p[kBorrowed]));
            } else if (swapping && swap_now) {
                PW_REQUIRE(swap());
            }
            for (int i = 0; i < kPlayers; ++i) {
                const double want = player_state(lib, p[i]).time_s + 1.0 / 30.0;
                ages_result r = AGES_REPLAY_PENDING;
                for (int k = 0; r == AGES_REPLAY_PENDING && k < 1000; ++k) {
                    if (i == kPulled) serve(lib, p[i], file.file);
                    const double now = player_state(lib, p[i]).time_s;
                    r = lib.api->advance(lib.ctx, p[i], want > now ? want - now : 0.0);
                    if (i == kAttached) break; // at the live edge it may wait
                }
                PW_REQUIRE(r >= 0);
                const ages_replay_player_state st = player_state(lib, p[i]);
                trace.push_back(us_of(st.time_s));
                trace.push_back(outputs(lib, world(i), p[i]));
                if (i == kPulled) { // let read-ahead bring in the frame to blend toward
                    serve(lib, p[i], file.file);
                    PW_REQUIRE(lib.api->advance(lib.ctx, p[i], 0.0) >= 0);
                    trace.push_back(outputs(lib, world(i), p[i]));
                }
                uint64_t h = 0;
                PW_REQUIRE(sample(lib, world(i), p[i], &h));
                trace.push_back(h);
            }
        }
        return true;
    }
};

bool same_as_uninterrupted() {
    std::vector<uint64_t> want;
    {
        Run plain;
        PW_REQUIRE(plain.run(false));
        want = plain.trace;
        plain.lib.close();
    }
    PW_REQUIRE(test_host_live_bytes() == 0);
    Run swapped;
    PW_REQUIRE(swapped.run(true));
    PW_REQUIRE(swapped.swaps == 20);
    PW_REQUIRE(swapped.mid_seek >= 8);
    PW_REQUIRE(swapped.trace.size() == want.size());
    for (size_t i = 0; i < want.size(); ++i) {
        if (swapped.trace[i] != want[i]) printf("test_state_play: first difference at entry %zu\n", i);
        PW_REQUIRE(swapped.trace[i] == want[i]);
    }
    printf("test_state_play: %u swaps, %u in the middle of a seek\n", swapped.swaps, swapped.mid_seek);
    swapped.lib.close();
    PW_REQUIRE(test_host_live_bytes() == 0);
    return true;
}

// Damage inside the player chunks (the container CRC repaired) is refused or harmless.
bool damaged() {
    Lib lib;
    lib.open();
    Config cfg;
    cfg.objects = 20;
    cfg.frames = 150;
    cfg.shadow = false;
    World w(lib, cfg);
    w.record();
    PW_REQUIRE(lib.api->destroy_recorder(lib.ctx, w.rec) == AGES_OK);
    ages_replay_player p = {};
    const ages_replay_player_desc d = player_desc(AGES_REPLAY_SOURCE_MEMORY);
    PW_REQUIRE(lib.api->create_player(lib.ctx, &d, &p) == AGES_OK);
    PW_REQUIRE(lib.api->set_source_memory(lib.ctx, p, w.file.data(), w.file.size(), AGES_REPLAY_MEMF_COPY) ==
               AGES_OK);
    for (int i = 0; i < 60; ++i) PW_REQUIRE(lib.api->advance(lib.ctx, p, 1.0 / 20.0) == AGES_OK);
    const std::vector<uint8_t> good = save(lib);
    lib.close();

    size_t at = sizeof(ages_state_header), begin = 0, size = 0;
    while (at + sizeof(ages_state_chunk) <= good.size()) {
        ages_state_chunk c;
        memcpy(&c, good.data() + at, sizeof c);
        if (c.tag == AGES_FOURCC('R', 'P', 'L', 'Y')) {
            begin = at + sizeof c;
            size = (size_t)c.size;
        }
        at += sizeof c + ((c.size + 7) & ~7ull);
    }
    PW_REQUIRE(begin != 0 && size > w.file.size());

    // The fields before and after the copied file bytes: all of the player's own state.
    const size_t head = 8 + sizeof(ages_replay_player_desc) + 64; // see save_one in replay_state_play.cpp
    const size_t tail = begin + head + w.file.size();
    Rng rng(4);
    uint32_t refused = 0, loaded = 0;
    test_host_quiet(1);
    for (uint32_t i = 0; i < 1500; ++i) {
        std::vector<uint8_t> bad = good;
        for (uint32_t m = 1 + rng.below(3); m; --m) {
            const size_t where = rng.below(2) ? begin + rng.below((uint32_t)head)
                                 : rng.below(4) ? tail + rng.below((uint32_t)(begin + size - tail))
                                                : begin + rng.below((uint32_t)size);
            if (rng.below(2)) bad[where] ^= (uint8_t)(1u << rng.below(8));
            else bad[where] = rng.below(2) ? 0xFF : (uint8_t)rng.next();
        }
        ages_state_header h;
        memcpy(&h, bad.data(), sizeof h);
        h.crc32 = ages::replay::crc32(bad.data() + sizeof h, bad.size() - sizeof h);
        memcpy(bad.data(), &h, sizeof h);
        lib.open();
        const ages_result r = lib.desc->state_load(lib.ctx, bad.data(), bad.size());
        if (r != AGES_OK) {
            ++refused;
        } else { // whatever it holds now must be safe to drive
            ++loaded;
            lib.api->advance(lib.ctx, p, 0.1);
            lib.api->seek(lib.ctx, p, 1.0);
            ages_replay_change c[64];
            uint32_t n = 0;
            lib.api->get_changes(lib.ctx, p, c, 64, &n);
            for (uint32_t slot = 0; slot < 64; ++slot) {
                uint8_t v[64];
                lib.api->read_value(lib.ctx, p, slot, kChData, v, sizeof v, &n);
            }
        }
        lib.close();
        PW_REQUIRE(test_host_live_bytes() == 0);
    }
    // A cut blob never loads.
    for (size_t cut = 0; cut < good.size(); cut += 997) {
        lib.open();
        PW_REQUIRE(lib.desc->state_load(lib.ctx, good.data(), cut) < 0);
        lib.close();
    }
    test_host_quiet(0);
    printf("test_state_play: %u damaged blobs refused, %u loaded\n", refused, loaded);
    PW_REQUIRE(refused > 200);
    PW_REQUIRE(test_host_live_bytes() == 0);
    return true;
}

} // namespace

int main() {
    T_CHECK(same_as_uninterrupted());
    T_CHECK(damaged());
    return t_finish("test_state_play");
}
