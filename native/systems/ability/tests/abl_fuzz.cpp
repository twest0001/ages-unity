// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mutated ability assets and mutated state blobs holding grants and activations.
// Nothing may crash or leak; run under ASan+UBSan by the debug preset.
#include <stddef.h>

#include "abl_rig.hpp"

using namespace abl;

namespace {

constexpr uint32_t kIterations = 100000;
constexpr uint64_t kCost = 10, kCooldown = 11, kGive = 12, kDamage = 13;
constexpr uint64_t kBolt = 100, kPassive = 101, kReact = 102;

struct Random {
    uint32_t s;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    uint32_t below(uint32_t n) { return n ? next() % n : 0; }
};

const std::vector<const char*> kNames = {
    "Ability.Bolt", "Ability.React", "Cooldown.Bolt", "State.Casting", "State.Hurt",
    "Event.Hit",    "Cue.Fire",      "Block.A",       "Need.A",
};

Ability bolt()
{
    Ability a(kBolt);
    a.cost(kCost).cooldown(kCooldown).flags(AGES_AB_ABL_AUTO_COMMIT).auto_end(0.5f);
    a.effect(kDamage, AGES_AB_TARGET_EVENT_INSTIGATOR);
    a.trigger(tag("Event.Hit"), AGES_AB_TRIGGER_GAMEPLAY_EVENT);
    a.asset = {tag("Ability.Bolt")};
    a.owned = {tag("State.Casting")};
    a.block_with = {tag("Ability.React")};
    a.cancel_with = {tag("Ability.React")};
    a.blocked = {tag("Block.A")};
    a.source_blocked = {tag("Block.A")};
    a.target_blocked = {tag("Block.A")};
    return a;
}

// Everything the abilities refer to, except the one under test.
std::vector<Bytes> shared_assets(Host& host)
{
    std::vector<Bytes> out = tag_assets(host, kNames, {"Cue.Fire"});
    out.push_back(schema(kSchema, {attr(name_id("Mana"), 100)}));
    out.push_back(Effect(kCost).add(name_id("Mana"), -5).build());
    out.push_back(Effect(kCooldown).lasts(1).grant_tag(tag("Cooldown.Bolt")).build());
    out.push_back(Effect(kDamage).add(name_id("Mana"), -1).cue(tag("Cue.Fire")).build());
    out.push_back(Effect(kGive).infinite().grant_ability(kReact, AGES_AB_GRANTED_ABILITY_CANCEL_IMMEDIATELY).build());
    Ability passive(kPassive);
    passive.flags(AGES_AB_ABL_ACTIVATE_ON_GRANTED);
    passive.owned = {tag("State.Casting")};
    out.push_back(passive.build());
    Ability react(kReact);
    react.per_execution().trigger(tag("State.Hurt"), AGES_AB_TRIGGER_OWNED_TAG_PRESENT);
    react.asset = {tag("Ability.React")};
    out.push_back(react.build());
    return out;
}

struct Instance {
    const ages_plugin_desc* desc;
    const ages_ability_api* api;
    Host& host;
    ages_plugin_ctx* ctx = nullptr;

    Instance(Host& h, const std::vector<Bytes>& assets) : desc(ages_plugin_get(AGES_ABI_MAJOR)), host(h)
    {
        api = static_cast<const ages_ability_api*>(desc->api);
        start(assets);
    }
    void start(const std::vector<Bytes>& assets)
    {
        if (desc->init(&host.api, &ctx) < 0) abort();
        for (const Bytes& b : assets)
            if (api->asset_register(ctx, b.data(), b.size()) != AGES_OK) abort();
    }
    void stop()
    {
        if (ctx) desc->shutdown(ctx);
        ctx = nullptr;
    }
    ~Instance() { stop(); }

    // Poke every ability path on a world; none of the results matter.
    void exercise(ages_ab_world w, ages_ab_actor a, ages_ab_actor b)
    {
        ages_ab_grant grants[8] = {};
        uint32_t n = 0;
        api->grants_list(ctx, w, a, grants, 8, &n);
        for (uint32_t i = 0; i < n && i < 8; ++i) {
            ages_ab_can_activate can;
            api->abilities_can_activate(ctx, w, grants[i], &can);
            ages_ab_activate_req q = {};
            q.grant = grants[i];
            ages_ab_activate_result r;
            api->abilities_try_activate(ctx, w, &q, 1, &r);
        }
        ages_ab_gameplay_event e = {};
        e.target = a;
        e.instigator = b;
        e.tag = tag("Event.Hit");
        api->gameplay_events_send(ctx, w, &e, 1, nullptr);
        const ages_ab_input in = {a, 1, 1};
        api->inputs_send(ctx, w, &in, 1);
        const ages_ab_tag_delta hurt = {a, tag("State.Hurt"), 1};
        api->tags_add_loose(ctx, w, &hurt, 1);
        api->frame_step(ctx, w, 0.4f);
        api->frame_step(ctx, w, 0.4f);
        ages_ab_activation acts[8] = {};
        api->activations_list(ctx, w, a, acts, 8, &n);
        if (n) {
            int32_t result;
            api->abilities_commit(ctx, w, acts, 1, AGES_AB_COMMIT_ALL, &result);
            api->abilities_end(ctx, w, acts, 1, 0);
        }
        const ages_ab_cancel_req all = {a, {0}, tag_set({}), tag_set({})};
        api->abilities_cancel(ctx, w, &all, 1);
        if (n) api->abilities_remove(ctx, w, grants, 1, 0);
        const ages_ab_event* events = nullptr;
        uint64_t count = 0;
        if (api->events_get(ctx, w, &events, &count) == AGES_OK) api->events_consume(ctx, w, count);
    }
};

// A world with two actors, one grant of each kind and live activations.
ages_ab_world populate(Instance& in, ages_ab_actor out[2])
{
    ages_ab_world_desc d = {};
    d.size = sizeof d;
    d.version = AGES_AB_WORLD_DESC_VERSION;
    d.seed = 3;
    ages_ab_world w = {0};
    if (in.api->world_create(in.ctx, &d, &w) < 0) abort();
    ages_ab_actor_desc a = {};
    a.schema = kSchema;
    a.level = 1;
    const ages_ab_actor_desc two[2] = {a, a};
    if (in.api->actors_create(in.ctx, w, two, 2, out) < 0) abort();
    const uint64_t defs[3] = {kBolt, kPassive, kReact};
    for (uint64_t def : defs) {
        ages_ab_grant_desc g = {};
        g.actor = out[0];
        g.def = def;
        g.level = 1;
        g.input_id = def == kBolt ? 1 : -1;
        ages_ab_grant grant;
        in.api->abilities_grant(in.ctx, w, &g, 1, &grant);
    }
    ages_ab_effect_spec s = {};
    s.def = kGive;
    s.source = s.target = out[0];
    s.level = s.ability_level = 1;
    ages_ab_apply_result r;
    in.api->effects_apply(in.ctx, w, &s, 1, &r);
    return w;
}

// Random damage; offsets below `keep` are left alone.
Bytes mutate(const Bytes& good, size_t keep, Random& rng)
{
    Bytes b = good;
    const uint32_t edits = 1 + rng.below(4);
    for (uint32_t e = 0; e < edits; ++e) {
        const size_t room = b.size() - keep;
        if (!room) break;
        const size_t at = keep + rng.below(uint32_t(room));
        switch (rng.below(5)) {
        case 0: b[at] ^= uint8_t(1u << rng.below(8)); break;
        case 1: b[at] = uint8_t(rng.next()); break;
        case 2:
        case 3: {
            const uint32_t values[6] = {0, 1, 0x7fffffffu, 0xffffffffu, uint32_t(b.size()), rng.next()};
            const uint32_t v = values[rng.below(6)];
            const size_t aligned = at & ~size_t(3);
            if (aligned >= keep && aligned + 4 <= b.size()) memcpy(b.data() + aligned, &v, 4);
            break;
        }
        default:
            if (rng.below(8) == 0) b.resize(at);
            break;
        }
    }
    return b;
}

uint32_t crc32(const uint8_t* p, size_t n)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

void test_assets()
{
    Host host;
    host.quiet = true;
    const std::vector<Bytes> shared = shared_assets(host);
    const Bytes good = bolt().build();
    Random rng{0x9e3779b9u};
    uint32_t registered = 0, linked = 0;
    for (uint32_t i = 0; i < kIterations; ++i) {
        // Mostly past the header, so mutants reach the definition checks.
        Bytes bad = mutate(good, i % 16 ? sizeof(ages_ab_asset_header) : 0, rng);
        if (bad.size() >= sizeof(ages_ab_asset_header) && i % 16) {
            const uint64_t size = bad.size();
            memcpy(bad.data() + offsetof(ages_ab_asset_header, total_size), &size, 8);
        }
        Instance in(host, shared);
        if (in.api->asset_register(in.ctx, bad.data(), bad.size()) != AGES_OK) continue;
        ++registered;
        if (in.api->assets_link(in.ctx, 0) != AGES_OK) continue;
        ++linked;
        ages_ab_actor a[2];
        const ages_ab_world w = populate(in, a);
        in.exercise(w, a[0], a[1]);
    }
    printf("  asset fuzz: %u of %u registered, %u linked\n", registered, kIterations, linked);
    CHECK(linked > 0);
    CHECK(host.live == 0);
}

void test_state()
{
    Host host;
    host.quiet = true;
    std::vector<Bytes> assets = shared_assets(host);
    assets.push_back(bolt().build());
    Bytes good;
    ages_ab_world world;
    ages_ab_actor actors[2];
    {
        Instance in(host, assets);
        CHECK(in.api->assets_link(in.ctx, 0) == AGES_OK);
        world = populate(in, actors);
        ages_ab_activate_req q = {};
        q.mode = AGES_AB_ACTIVATE_BY_DEF;
        q.actor = actors[0];
        q.def = kBolt;
        ages_ab_activate_result r;
        in.api->abilities_try_activate(in.ctx, world, &q, 1, &r);
        CHECK(r.result == AGES_AB_ACT_OK);  // one activation with a pending timer
        const ages_writer out = {&good, append_bytes};
        CHECK(in.desc->state_save(in.ctx, &out) == AGES_OK);
    }

    Random rng{0x2545f491u};
    uint32_t accepted = 0;
    Instance in(host, assets);
    CHECK(in.api->assets_link(in.ctx, 0) == AGES_OK);
    CHECK(in.desc->state_load(in.ctx, good.data(), good.size()) == AGES_OK);
    in.stop();
    in.start(assets);
    in.api->assets_link(in.ctx, 0);
    for (uint32_t i = 0; i < kIterations; ++i) {
        Bytes bad = mutate(good, sizeof(ages_state_header), rng);
        // Most mutants get past the size and CRC checks.
        if (i % 8) {
            const uint64_t size = bad.size();
            const uint32_t crc = crc32(bad.data() + sizeof(ages_state_header), bad.size() - sizeof(ages_state_header));
            memcpy(bad.data() + offsetof(ages_state_header, total_size), &size, 8);
            memcpy(bad.data() + offsetof(ages_state_header, crc32), &crc, 4);
        }
        if (in.desc->state_load(in.ctx, bad.data(), bad.size()) != AGES_OK) continue;
        ++accepted;
        in.exercise(world, actors[0], actors[1]);
        Bytes again;
        const ages_writer out = {&again, append_bytes};
        in.desc->state_save(in.ctx, &out);
        in.stop();
        in.start(assets);
        in.api->assets_link(in.ctx, 0);
    }
    in.stop();
    printf("  state fuzz: %u of %u mutants loaded\n", accepted, kIterations);
    CHECK(accepted > 0);
    CHECK(host.live == 0);
}

}  // namespace

int main()
{
    section("ABL-B-4 fuzz ability assets", test_assets);
    section("ABL-B-4 fuzz state with grants and activations", test_state);
    return g_failures ? 1 : 0;
}
