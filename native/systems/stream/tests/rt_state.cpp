// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State: save/load round trip, a run that swaps its library image state many
// times against one that never does, restore by key after a re-cook, refusals
// and the debug snapshot.
#include <math.h>
#include <stdio.h>

#include <memory>
#include <utility>

#include "ages/core/blob.hpp"
#include "tests/rt_support.hpp"

using namespace rt;

namespace {

// An engine that finishes each command 1..4 frames later, walks two sources and
// toggles layers. Everything it decides comes from its own state, so two copies
// given the same commands stay identical.
struct Player {
    ages::Rng rng{9};
    std::vector<std::pair<int, ages_stream_cell_report>> pending;
    int frame = 0;

    void step(World& w)
    {
        ++frame;
        for (size_t i = 0; i < pending.size();) {
            if (pending[i].first > frame) {
                ++i;
                continue;
            }
            w.reports.push_back(pending[i].second);
            pending.erase(pending.begin() + long(i));
        }
        const float a = float(frame) * 0.01f;
        w.sources = {source(1, 1600 + 900 * cosf(a), 1600 + 900 * sinf(a)),
                     source(2, 800 + float(frame % 400) * 6, 2400)};
        w.sources[0].flags = AGES_STREAM_SRC_VELOCITY_SORT | AGES_STREAM_SRC_BLOCK_ON_SLOW;
        w.sources[1].target_state = AGES_STREAM_LOADED;
        if (frame % 211 == 0) CHECK(w.set_layer(0, (frame / 211) % 2 ? 2 : 0) == AGES_OK);
        if (frame % 337 == 0) CHECK(w.set_layer(1, (frame / 337) % 2 ? 1 : 2) == AGES_OK);
        w.frame();
        for (const ages_stream_command& c : w.commands) {
            int32_t state;
            if (c.op == AGES_STREAM_OP_LOAD || c.op == AGES_STREAM_OP_DEACTIVATE) state = AGES_STREAM_LOADED;
            else if (c.op == AGES_STREAM_OP_ACTIVATE) state = AGES_STREAM_ACTIVATED;
            else if (c.op == AGES_STREAM_OP_UNLOAD) state = AGES_STREAM_UNLOADED;
            else continue;
            if (rng.next_below(50) == 0 && state != AGES_STREAM_UNLOADED) state = AGES_STREAM_FAILED;
            pending.push_back({frame + 1 + int(rng.next_below(4)), {c.index, state}});
        }
    }
};

bool same_commands(const World& a, const World& b)
{
    return a.commands.size() == b.commands.size() &&
           (a.commands.empty() ||
            memcmp(a.commands.data(), b.commands.data(), a.commands.size() * sizeof(ages_stream_command)) == 0);
}

struct Session {
    std::unique_ptr<Lib> lib;
    std::unique_ptr<World> world;
    Player player;
};

void swap_equivalence(Host& host, const Scene& scene)
{
    Session plain, swapped;
    Bytes layout;
    for (Session* s : {&plain, &swapped}) {
        s->lib = std::make_unique<Lib>(host);
        layout = scene.cook(*s->lib);
        CHECK(s->lib->add_layout(1, layout) == AGES_OK);
        s->world = std::make_unique<World>(*s->lib, 1);
    }
    uint64_t commands = 0, swaps = 0, proxy_ops = 0;
    for (int f = 0; f < 1500; ++f) {
        if (f % 13 == 5) {
            const Bytes saved = swapped.lib->save();
            const ages_stream_world handle = swapped.world->handle;
            const double time = swapped.world->time;
            auto reports = swapped.world->reports;
            auto lib = std::make_unique<Lib>(host);
            CHECK(lib->add_layout(1, layout) == AGES_OK);
            CHECK(lib->load(saved) == AGES_OK);
            CHECK(lib->save() == saved);
            swapped.world = std::make_unique<World>(*lib, handle);
            swapped.world->time = time;
            swapped.world->reports = reports;
            swapped.lib = std::move(lib);
            ++swaps;
        }
        plain.player.step(*plain.world);
        swapped.player.step(*swapped.world);
        CHECK(same_commands(*plain.world, *swapped.world));
        CHECK(plain.world->result.flags == swapped.world->result.flags &&
              plain.world->result.cells_wanted == swapped.world->result.cells_wanted &&
              plain.world->result.proxies_visible == swapped.world->result.proxies_visible &&
              plain.world->result.loads_in_flight == swapped.world->result.loads_in_flight);
        commands += plain.world->commands.size();
        for (const ages_stream_command& c : plain.world->commands) proxy_ops += c.op >= AGES_STREAM_OP_PROXY_WARMUP;
    }
    CHECK(commands > 500 && proxy_ops > 20 && swaps > 100);
    CHECK(plain.lib->save() == swapped.lib->save());
    printf("AGES-PASS ws-a.4-state %llu swaps, %llu commands identical to the unswapped run\n",
           static_cast<unsigned long long>(swaps), static_cast<unsigned long long>(commands));
}

void recook(Host& host)
{
    const Scene before = grid_scene(32), after = grid_scene(32, 10);
    CHECK(after.cells.size() < before.cells.size() - 90);

    Lib old_lib(host);
    CHECK(old_lib.add_layout(1, before.cook(old_lib)) == AGES_OK);
    World old_world(old_lib, 1);
    Player player;
    for (int f = 0; f < 700; ++f) player.step(old_world);
    const Bytes saved = old_lib.save();

    Lib lib(host);
    CHECK(lib.add_layout(1, after.cook(lib)) == AGES_OK);
    CHECK(lib.load(saved) == AGES_OK);
    World world(lib, old_world.handle);
    CHECK(world.info.cell_count == after.cells.size() && world.info.frame == 700);

    uint32_t kept = 0, active = 0;
    for (uint32_t c = 0; c < after.cells.size(); ++c) {
        uint32_t was = 0;
        while (before.cells[was].key != after.cells[c].key) ++was;
        const ages_stream_cell_runtime a = old_world.cell(was), b = world.cell(c);
        CHECK(a.current == b.current && a.wanted == b.wanted && a.pending_op == b.pending_op);
        ++kept;
        active += b.current == AGES_STREAM_ACTIVATED;
    }
    CHECK(kept == after.cells.size() && active > 20);

    // The world carries on: every wanted cell settles.
    world.time = old_world.time;
    world.sources = old_world.sources;
    // Reports for pending ops arrive in the new image, by the new indices.
    for (uint32_t c = 0; c < world.info.cell_count; ++c) {
        const ages_stream_cell_runtime r = world.cell(c);
        if (r.pending_op == AGES_STREAM_OP_LOAD) world.reports.push_back({c, AGES_STREAM_LOADED});
        else if (r.pending_op == AGES_STREAM_OP_ACTIVATE) world.reports.push_back({c, AGES_STREAM_ACTIVATED});
        else if (r.pending_op == AGES_STREAM_OP_DEACTIVATE) world.reports.push_back({c, AGES_STREAM_LOADED});
        else if (r.pending_op == AGES_STREAM_OP_UNLOAD) world.reports.push_back({c, AGES_STREAM_UNLOADED});
    }
    world.run(200);
    for (uint32_t c = 0; c < world.info.cell_count; ++c) {
        const ages_stream_cell_runtime r = world.cell(c);
        CHECK(r.current == r.wanted && r.pending_op == 0);
    }
    printf("AGES-PASS ws-a.4-recook %u of %u cells restored by key after removing %zu\n", kept,
           uint32_t(after.cells.size()), before.cells.size() - after.cells.size());
}

void refusals(Host& host)
{
    const Scene scene = grid_scene(16);
    Lib lib(host);
    CHECK(lib.add_layout(1, scene.cook(lib)) == AGES_OK);
    World world(lib, 1);
    Player player;
    for (int f = 0; f < 100; ++f) player.step(world);
    const Bytes saved = lib.save();

    Lib empty(host);
    const Bytes nothing = empty.save();
    CHECK(empty.load(saved) == AGES_ERR_NOT_FOUND);  // layout not registered
    CHECK(empty.save() == nothing);

    Bytes wrong = saved;
    ages_state_header header;
    memcpy(&header, wrong.data(), sizeof header);
    header.schema = 2;
    memcpy(wrong.data(), &header, sizeof header);
    CHECK(lib.load(wrong) == AGES_ERR_VERSION);
    CHECK(lib.save() == nothing);  // left empty
    wrong = saved;
    wrong.back() ^= 1;
    CHECK(lib.load(wrong) == AGES_ERR_CORRUPT_DATA);
    CHECK(lib.load(saved) == AGES_OK);
    CHECK(lib.save() == saved);

    Bytes snapshot;
    const ages_writer out = writer(&snapshot);
    World again(lib, world.handle);
    CHECK(lib.api->debug_snapshot(lib.ctx, again.handle, &out) == AGES_OK);
    ages::BlobReader reader;
    CHECK(reader.open(snapshot.data(), snapshot.size(), "stream") == AGES_OK);
    ages_state_chunk chunk;
    int chunks = 0;
    while (reader.next_chunk(&chunk)) {
        if (chunk.tag == AGES_FOURCC('D', 'C', 'E', 'L'))
            CHECK(chunk.size == uint64_t(again.info.cell_count) * sizeof(ages_stream_cell_runtime));
        ++chunks;
    }
    CHECK(chunks == 4);
    printf("AGES-PASS ws-a.2-state round trip, missing layout, bad schema, bad checksum, snapshot\n");
}

}  // namespace

int main()
{
    Host host;
    swap_equivalence(host, grid_scene(32));
    recook(host);
    refusals(host);
    CHECK(host.live == 0);
    return 0;
}
