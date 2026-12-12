// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A server and a client, each its own plugin context, joined by the loopback.
// Shared by the net tests: a small cooked ability set and a frame driver.
#pragma once

#include <algorithm>
#include <memory>

#include "abl_rig.hpp"
#include "net_loopback.hpp"

namespace netfix {

using namespace abl;

inline constexpr uint64_t kCost = 10, kCooldown = 11, kBuff = 12, kHeal = 13;
inline constexpr uint64_t kCast = 100;
// One ability per execution and security policy: kMatrix + execution * 4 + security.
inline constexpr uint64_t kMatrix = 200;

inline const std::vector<const char*> kTags = {"Ability.Cast", "Ability.Matrix", "Cooldown.Cast", "Status.Casting",
                                               "Status.Buffed", "Cue.Cast",      "Cue.Buff"};

inline std::vector<Bytes> assets()
{
    const uint32_t max_health = name_id("MaxHealth"), health = name_id("Health"), max_mana = name_id("MaxMana"),
                   mana = name_id("Mana"), speed = name_id("MoveSpeed");
    std::vector<Bytes> out;
    const uint32_t rep = AGES_AB_ATTR_REPLICATED;
    ages_ab_attr_def h = attr_capped(health, 50, max_health), m = attr_capped(mana, 100, max_mana);
    h.flags = m.flags = rep;
    out.push_back(schema(kSchema, {attr(max_health, 100, rep), h, attr(max_mana, 100, rep), m, attr(speed, 600, rep)}));
    out.push_back(Effect(kCost).add(mana, -30).build());
    out.push_back(Effect(kCooldown).lasts(2.0f).grant_tag(tag("Cooldown.Cast")).build());
    out.push_back(Effect(kBuff).lasts(5.0f).add(speed, 100).grant_tag(tag("Status.Buffed")).cue(tag("Cue.Buff")).build());
    out.push_back(Effect(kHeal).add(health, 10).cue(tag("Cue.Cast")).build());
    {
        Ability a(kCast);
        a.cost(kCost).cooldown(kCooldown).effect(kBuff).effect(kHeal).auto_end(0.5f);
        a.def.flags |= AGES_AB_ABL_AUTO_COMMIT | AGES_AB_ABL_SERVER_RESPECTS_REMOTE_CANCEL;
        a.asset = {tag("Ability.Cast")};
        a.owned = {tag("Status.Casting")};
        out.push_back(a.build());
    }
    for (int32_t execution = 0; execution < 4; ++execution)
        for (int32_t security = 0; security < 4; ++security) {
            Ability a(kMatrix + uint64_t(execution) * 4 + uint64_t(security));
            a.net(execution);
            a.def.net_security = security;
            a.def.flags |= AGES_AB_ABL_SERVER_RESPECTS_REMOTE_CANCEL;
            a.asset = {tag("Ability.Matrix")};
            a.owned = {tag("Status.Casting")};
            out.push_back(a.build());
        }
    return out;
}

inline int g_warnings = 0;
inline void AGES_CALL count_log(void*, int32_t level, const char*, const char* message)
{
    if (level == AGES_LOG_WARN) ++g_warnings;
    if (level >= AGES_LOG_ERROR) printf("  [log] %s\n", message);
}

struct Side : Rig {
    explicit Side(int32_t net_mode) : Rig(kTags, {"Cue.Cast", "Cue.Buff"}, net_mode)
    {
        host.api.log = count_log;
        CHECK(api->world_destroy(ctx, world) == AGES_OK);
        ages_ab_world_desc d = {};
        d.size = sizeof d;
        d.version = AGES_AB_WORLD_DESC_VERSION;
        d.net_mode = net_mode;
        d.flags = AGES_AB_WORLD_EVENTS_ALL_TAGS | AGES_AB_WORLD_EVENTS_ALL_ATTRIBUTES;
        d.seed = 1;
        CHECK(api->world_create(ctx, &d, &world) == AGES_OK);
        for (const Bytes& b : assets()) reg(b);
        link();
    }

    // Save, unload, load again: what a hot swap does to one process.
    void swap()
    {
        const Bytes saved = save();
        desc->shutdown(ctx);
        ctx = nullptr;
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        for (const Bytes& b : tag_assets(host, kTags, {"Cue.Cast", "Cue.Buff"})) reg(b);
        for (const Bytes& b : assets()) reg(b);
        link();
        CHECK(desc->state_load(ctx, saved.data(), saved.size()) == AGES_OK);
    }

    ages_ab_grant grant_of(ages_ab_actor a, uint64_t def)
    {
        ages_ab_grant list[64];
        uint32_t n = 0;
        CHECK(api->grants_list(ctx, world, a, list, 64, &n) == AGES_OK);
        for (uint32_t i = 0; i < n; ++i)
            if (info(list[i]).def == def) return list[i];
        return ages_ab_grant{0};
    }
    uint32_t active(ages_ab_actor a)
    {
        ages_ab_activation list[64];
        uint32_t n = 0;
        CHECK(api->activations_list(ctx, world, a, list, 64, &n) == AGES_OK);
        return n;
    }
    ages_ab_activation first_activation(ages_ab_actor a)
    {
        ages_ab_activation list[64];
        uint32_t n = 0;
        CHECK(api->activations_list(ctx, world, a, list, 64, &n) == AGES_OK);
        return n ? list[0] : ages_ab_activation{0};
    }
};

struct Net {
    Side server{AGES_AB_NET_SERVER};
    Side client{AGES_AB_NET_CLIENT};
    std::unique_ptr<netlb> link{new netlb};
    uint64_t frame = 0;

    explicit Net(uint32_t rtt_ms = 100, uint32_t jitter_ms = 10, uint32_t loss_permille = 0, uint64_t seed = 7)
    {
        netlb_init(link.get(), seed, rtt_ms, jitter_ms, loss_permille);
    }

    // One actor in both worlds; returns its index in link->actors.
    uint32_t add_actor(bool owned)
    {
        netlb_actor& a = link->actors[link->actor_count];
        ages_ab_actor_desc d = {};
        d.schema = kSchema;
        d.level = 1.0f;
        d.net_id = 1 + link->actor_count;
        d.owner_peer = owned ? NETLB_PEER : 0;
        d.net_role = AGES_AB_ROLE_AUTHORITY;
        CHECK(server.api->actors_create(server.ctx, server.world, &d, 1, &a.server) == AGES_OK);
        d.owner_peer = 0;
        d.net_role = owned ? AGES_AB_ROLE_AUTONOMOUS : AGES_AB_ROLE_SIMULATED;
        CHECK(client.api->actors_create(client.ctx, client.world, &d, 1, &a.client) == AGES_OK);
        a.net_id = d.net_id;
        a.owned = owned ? 1 : 0;
        return link->actor_count++;
    }
    ages_ab_actor on_server(uint32_t i) const { return link->actors[i].server; }
    ages_ab_actor on_client(uint32_t i) const { return link->actors[i].client; }

    void tick()
    {
        const uint64_t now = frame * 33;
        netlb_deliver(link.get(), server.api, server.ctx, server.world, client.ctx, client.world, now);
        server.step(1.0f / 30.0f);
        client.step(1.0f / 30.0f);
        server.drain();
        client.drain();
        flush();
        ++frame;
    }
    // What was queued by calls between ticks goes out at the current time.
    void flush()
    {
        const uint64_t now = frame * 33;
        netlb_collect(link.get(), client.api, client.ctx, client.world, 1, now);
        netlb_collect(link.get(), server.api, server.ctx, server.world, 0, now);
        netlb_snapshot(link.get(), server.api, server.ctx, server.world, now);
    }
    void run(int frames)
    {
        for (int i = 0; i < frames; ++i) tick();
    }
    uint32_t mismatches()
    {
        const uint32_t attributes[] = {name_id("Health"), name_id("Mana"), name_id("MaxHealth"), name_id("MoveSpeed")};
        return netlb_mismatches(link.get(), server.api, server.ctx, server.world, client.ctx, client.world, attributes,
                                4, 1e-4f);
    }
    void healthy()
    {
        CHECK(link->stats.errors == 0);
        CHECK(link->stats.overflow == 0);
    }
};

// Cue events of one kind for one cue tag.
inline int cues(const std::vector<ages_ab_event>& events, const char* cue_tag, int32_t cue_event)
{
    int n = 0;
    for (const ages_ab_event& e : events)
        n += e.kind == AGES_AB_EV_CUE && e.tag == tag(cue_tag) && e.i0 == cue_event;
    return n;
}
// Failure codes are negative, so "any i0" needs a value no event uses.
inline int events_of(const std::vector<ages_ab_event>& events, int32_t kind, int32_t i0 = INT32_MIN)
{
    int n = 0;
    for (const ages_ab_event& e : events) n += e.kind == kind && (i0 == INT32_MIN || e.i0 == i0);
    return n;
}

}  // namespace netfix
