// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-C-3: net_arena at 100 ms round trip and 5% loss for 5000 frames, with and
// without every third activation refused (golden trace). ABL-C-4: swapping the
// client or the server library mid-run changes nothing.
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "net_fixture.hpp"

#include "../../../hosts/cli/scenarios_ability_net.c"

using namespace netfix;

void ages_cli_trace(ages_cli_env* env, const void* data, uint64_t size)
{
    const unsigned char* p = static_cast<const unsigned char*>(data);
    for (uint64_t i = 0; i < size; ++i) env->trace = (env->trace ^ p[i]) * 0x100000001b3ull;
}

namespace {

constexpr uint32_t kFrames = 5000;
constexpr const char* kGolden = "tests/net_reject_trace.txt";

struct Result {
    uint64_t trace = 0, caught_up = 0, rejected = 0, failed = 0, forced = 0;
    netlb_stats stats = {};
    std::string log;  // "frame caught_up|rejected" per settled prediction
};

Result arena(uint32_t reject_every)
{
    const ages_cli_scenario& sc = ages_cli_scenario_ability_net;
    Host host;
    const ages_space space = host.space;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    std::unique_ptr<net_state> state(new net_state());
    state->reject_every = reject_every;
    ages_cli_env env = {};
    env.space = &space;
    env.trace = 0xcbf29ce484222325ull;
    env.system.size = sizeof env.system;
    env.system.desc = desc;
    env.system.api = desc->api;
    Result out;
    CHECK(desc->init(&host.api, &env.system.ctx) == AGES_OK);
    CHECK(sc.assets(&env, state.get(), &env.system) == AGES_OK);
    CHECK(sc.setup(&env, state.get()) == AGES_OK);
    uint64_t caught = 0, rejected = 0;
    for (uint32_t f = 0; f < kFrames; ++f) {
        env.frame = f;
        if (sc.frame(&env, state.get()) != AGES_OK) {
            CHECK(!"frame failed");
            break;
        }
        for (; caught < state->caught_up; ++caught) out.log += std::to_string(f) + " caught_up\n";
        for (; rejected < state->rejected; ++rejected) out.log += std::to_string(f) + " rejected\n";
    }
    const ages_ability_api* api = static_cast<const ages_ability_api*>(desc->api);
    const uint32_t attributes[] = {name_id("Health"), name_id("Mana"),     name_id("MaxHealth"),
                                   name_id("MaxMana"), name_id("MoveSpeed"), name_id("Shield")};
    CHECK(netlb_mismatches(&state->link, api, env.system.ctx, state->server, env.system.ctx, state->client,
                           attributes, 6, 1e-4f) == 0);
    CHECK(netlb_idle(&state->link) || state->link.stats.snapshots[0] > 0);
    out.trace = env.trace;
    out.caught_up = state->caught_up;
    out.rejected = state->rejected;
    out.failed = state->failed_rejected;
    out.forced = state->link.stats.forced_rejects;
    out.stats = state->link.stats;
    CHECK(out.stats.errors == 0 && out.stats.overflow == 0);
    desc->shutdown(env.system.ctx);
    CHECK(host.live == 0);
    return out;
}

void report(const Result& r)
{
    for (int a = 0; a < 2; ++a)
        printf("  %s: %llu snapshots, %llu bytes mean, %llu max, %.1f KiB/s at 30 Hz\n", a ? "PROXY" : "OWNER",
               static_cast<unsigned long long>(r.stats.snapshots[a]),
               static_cast<unsigned long long>(r.stats.snapshots[a] ? r.stats.bytes[a] / r.stats.snapshots[a] : 0),
               static_cast<unsigned long long>(r.stats.max_bytes[a]),
               double(r.stats.bytes[a]) / (double(kFrames) / 30.0) / 1024.0);
    printf("  %llu messages, %llu retransmits, %llu predictions accepted, %llu rejected\n",
           static_cast<unsigned long long>(r.stats.messages), static_cast<unsigned long long>(r.stats.lost),
           static_cast<unsigned long long>(r.caught_up), static_cast<unsigned long long>(r.rejected));
}

void plain()
{
    const Result a = arena(0);
    // Every predicted activation was settled, and enough happened to mean something.
    CHECK(a.caught_up > 50);
    CHECK(a.caught_up == a.stats.try_activate);
    CHECK(a.rejected == 0);
    CHECK(a.forced == 0);
    CHECK(arena(0).trace == a.trace);  // deterministic
    report(a);
}

void rejecting()
{
    const Result r = arena(3);
    CHECK(r.forced > 30);
    CHECK(r.rejected >= r.forced);
    CHECK(r.failed >= r.forced);
    if (const char* write = getenv("AGES_NET_WRITE_GOLDEN")) {
        FILE* f = fopen(write, "wb");
        CHECK(f != nullptr);
        if (f) {
            fwrite(r.log.data(), 1, r.log.size(), f);
            fclose(f);
        }
        return;
    }
    std::string golden;
    FILE* f = fopen(kGolden, "rb");
    CHECK(f != nullptr);
    if (!f) return;
    char buffer[4096];
    for (size_t n; (n = fread(buffer, 1, sizeof buffer, f)) > 0;) golden.append(buffer, n);
    fclose(f);
    CHECK(golden == r.log);
    report(r);
}

/* ---- ABL-C-4 --------------------------------------------------------------- */

// 0 no swap, 1 client every 200 frames, 2 server every 200 frames.
std::string play(int swapped)
{
    Net net(100, 10, 50, 11);
    const uint32_t me = net.add_actor(true);
    const uint32_t other = net.add_actor(false);
    net.server.grant(net.on_server(me), kCast);
    net.server.grant(net.on_server(other), kCast);
    net.link->reject_every = 4;
    std::string out;
    for (int f = 0; f < 1600; ++f) {
        // Swaps land while predictions are in flight.
        if (f % 200 == 107) {
            if (swapped == 1) net.client.swap();
            if (swapped == 2) net.server.swap();
        }
        // Mana does not regenerate; refill it so later activations still happen.
        if (f % 100 == 90)
            for (uint32_t i : {me, other}) {
                const ages_ab_attr_write w = {net.on_server(i), name_id("Mana"), 100.0f};
                CHECK(net.server.api->attributes_set_base(net.server.ctx, net.server.world, &w, 1) == AGES_OK);
            }
        if (f < 1300 && f % 100 == 5) {
            const ages_ab_actor a = net.on_client(me);
            net.client.activate(net.client.grant_of(a, kCast));
            net.flush();
        }
        if (f < 1300 && f % 170 == 20) net.server.activate(net.server.grant_of(net.on_server(other), kCast));
        net.tick();
        for (const ages_ab_event& e : net.client.events)
            if (e.kind == AGES_AB_EV_PREDICTION) out += std::to_string(f) + (e.i1 ? " ok\n" : " no\n");
        net.client.events.clear();
        net.server.events.clear();
        for (uint32_t i : {me, other})
            for (const char* name : {"Health", "Mana", "MoveSpeed"}) {
                out += std::to_string(net.client.value(net.on_client(i), name_id(name))) + ' ';
                out += std::to_string(net.server.value(net.on_server(i), name_id(name))) + ' ';
            }
        out += '\n';
    }
    CHECK(net.mismatches() == 0);
    net.healthy();
    return out;
}

void swaps()
{
    const std::string base = play(0);
    CHECK(base.find(" ok") != std::string::npos);
    CHECK(base.find(" no") != std::string::npos);
    CHECK(play(1) == base);
    CHECK(play(2) == base);
}

}  // namespace

int main()
{
    section("ABL-C-3 net_arena matches after inputs stop", plain);
    section("ABL-C-3 net_arena rejections (golden)", rejecting);
    section("ABL-C-4 swap client or server mid-run", swaps);
    return g_failures ? 1 : 0;
}
