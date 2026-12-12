// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// hero_arena is deterministic: the same events and state bytes whether the frame
// runs as one range or eight, and across a save and load half way through.
#include <string>
#include <vector>

#include "abl_hero_cook.hpp"

#include "../../../hosts/cli/scenarios_ability_abilities.c"

using namespace abl;

void ages_cli_trace(ages_cli_env* env, const void* data, uint64_t size)
{
    const unsigned char* p = static_cast<const unsigned char*>(data);
    for (uint64_t i = 0; i < size; ++i) env->trace = (env->trace ^ p[i]) * 0x100000001b3ull;
}

namespace {

constexpr uint32_t kFrames = 3000;

struct Run {
    std::vector<uint64_t> trace;  // running hash after each frame
    Bytes state;
    long activations = 0, ends = 0, failures = 0, cues = 0, inhibitions = 0;
};

Run play(uint32_t splits, uint32_t reload_at)
{
    const ages_cli_scenario& sc = ages_cli_scenario_ability_abilities;
    Host host;
    const ages_space space = host.space;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    hero_state state = {};
    state.splits = splits;
    ages_cli_env env = {};
    env.space = &space;
    env.trace = 0xcbf29ce484222325ull;
    env.system.size = sizeof env.system;
    env.system.desc = desc;
    env.system.api = desc->api;
    Run run;

    CHECK(desc->init(&host.api, &env.system.ctx) == AGES_OK);
    CHECK(sc.assets(&env, &state, &env.system) == AGES_OK);
    CHECK(sc.setup(&env, &state) == AGES_OK);
    for (uint32_t f = 0; f < kFrames; ++f) {
        if (reload_at && f == reload_at) {
            Bytes saved;
            const ages_writer out = {&saved, append_bytes};
            CHECK(desc->state_save(env.system.ctx, &out) == AGES_OK);
            desc->shutdown(env.system.ctx);
            CHECK(desc->init(&host.api, &env.system.ctx) == AGES_OK);
            CHECK(sc.assets(&env, &state, &env.system) == AGES_OK);
            CHECK(desc->state_load(env.system.ctx, saved.data(), saved.size()) == AGES_OK);
        }
        env.frame = f;
        if (sc.frame(&env, &state) != AGES_OK) {
            CHECK(!"frame failed");
            break;
        }
        run.trace.push_back(env.trace);
    }
    const ages_writer out = {&run.state, append_bytes};
    CHECK(desc->state_save(env.system.ctx, &out) == AGES_OK);
    desc->shutdown(env.system.ctx);
    CHECK(host.live == 0);
    return run;
}

void same(const Run& a, const Run& b)
{
    CHECK(a.trace.size() == kFrames && b.trace.size() == kFrames);
    for (size_t f = 0; f < a.trace.size() && f < b.trace.size(); ++f)
        if (a.trace[f] != b.trace[f]) {
            printf("  events differ first at frame %zu\n", f);
            CHECK(!"traces differ");
            break;
        }
    CHECK(a.state == b.state);
}

// The fight must really exercise the abilities, or equality says little.
void test_fight()
{
    const ages_cli_scenario& sc = ages_cli_scenario_ability_abilities;
    Host host;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    const ages_ability_api* api = static_cast<const ages_ability_api*>(desc->api);
    hero_state state = {};
    ages_cli_env env = {};
    env.system.desc = desc;
    env.system.api = desc->api;
    CHECK(desc->init(&host.api, &env.system.ctx) == AGES_OK);
    CHECK(sc.assets(&env, &state, &env.system) == AGES_OK);
    CHECK(sc.setup(&env, &state) == AGES_OK);
    for (uint32_t f = 0; f < 600; ++f) {
        env.frame = f;
        CHECK(sc.frame(&env, &state) == AGES_OK);
    }
    float mana = 0, health = 0;
    const ages_ab_attr_ref refs[2] = {{state.heroes[0], name_id("Mana"), 0}, {state.dummies[0], name_id("Health"), 0}};
    CHECK(api->attributes_read(env.system.ctx, state.world, &refs[0], 1, &mana, nullptr) == AGES_OK);
    CHECK(api->attributes_read(env.system.ctx, state.world, &refs[1], 1, &health, nullptr) == AGES_OK);
    CHECK(mana < 200.0f && health < 200.0f);
    CHECK(state.shots > 10);
    desc->shutdown(env.system.ctx);
}

void test_assets_current()
{
    Host host;
    const std::vector<Bytes> blobs = hero::assets(host);
    const size_t count = sizeof hero_assets / sizeof hero_assets[0];
    CHECK(blobs.size() == count);
    for (size_t i = 0; i < blobs.size() && i < count; ++i) {
        CHECK(blobs[i].size() == hero_assets[i].size);
        if (blobs[i].size() == hero_assets[i].size)
            CHECK(!memcmp(blobs[i].data(), hero_assets[i].words, blobs[i].size()));
    }
}

void test_determinism()
{
    const Run one = play(1, 0);
    same(one, play(8, 0));
    same(one, play(1, kFrames / 2));
}

}  // namespace

int main()
{
    if (const char* path = getenv("AGES_ABL_WRITE_ASSETS")) return abl::hero::write_header(path) ? 0 : 1;
    section("ABL-B-3 hero_arena assets are current", test_assets_current);
    section("ABL-B-3 hero_arena fights", test_fight);
    section("ABL-B-3 hero_arena 1 vs 8 ranges and save/load", test_determinism);
    return g_failures ? 1 : 0;
}
