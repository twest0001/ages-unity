// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Perception through the plugin table: sight, the event senses, memory and the
// state chunks. The test host is Z up, X forward, metres.
//
// Includes the derived defs header: it holds the public listener config structs.

#include <float.h>

#include <set>
#include <utility>
#include <vector>

#include "../../sobj/tests/test_host.hpp"
#include "ages/ages_envq.h"
#include "epic/include/ages/epic/ages_envq_defs.h"
#include "src/perception.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

const ages_plugin_desc* g_desc;
const ages_envq_api* g_api;

typedef std::vector<ages_envq_perception_event> Events;
typedef std::vector<ages_envq_los_request> Requests;

struct Fixture {
    ages_plugin_ctx* ctx = nullptr;
    ages_envq_world world{};

    explicit Fixture(float speed_of_sound = 0.0f)
    {
        CHECK(g_desc->init(test::host(), &ctx) == AGES_OK);
        ages_envq_world_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_ENVQ_WORLD_DESC_VERSION;
        d.cell_size = 5.0f;
        d.speed_of_sound = speed_of_sound;
        CHECK(g_api->world_create(ctx, &d, &world) == AGES_OK);
    }
    ~Fixture() { g_desc->shutdown(ctx); }

    void entity(uint64_t id, ages_vec3 pos, uint32_t team, uint32_t flags = 0, ages_vec3 velocity = {0, 0, 0})
    {
        ages_envq_entity_desc e = {};
        e.id = id;
        e.pos = pos;
        e.team = team;
        e.rot = ages_quat{0, 0, 0, 1};
        e.velocity = velocity;
        e.flags = flags;
        CHECK(g_api->entities_upsert(ctx, world, &e, 1) == AGES_OK);
    }
    ages_envq_listener listener(const ages_envq_listener_config& config, uint64_t body, uint32_t team)
    {
        ages_envq_listener_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_ENVQ_LISTENER_DESC_VERSION;
        d.body = body;
        d.team = team;
        d.config = &config;
        d.user = 77;
        ages_envq_listener out{};
        CHECK(g_api->listener_create(ctx, world, &d, &out) == AGES_OK);
        return out;
    }
    Requests begin(float dt)
    {
        Requests r(64);
        uint32_t n = 0;
        CHECK(g_api->perception_update_begin(ctx, world, dt, r.data(), 64, &n) == AGES_OK);
        r.resize(n);
        return r;
    }
    Events end(const std::vector<ages_envq_los_result>& results)
    {
        CHECK(g_api->perception_update_end(ctx, world, results.data(), uint32_t(results.size())) == AGES_OK);
        return drain();
    }
    Events drain()
    {
        Events out(512);
        uint32_t n = 0;
        CHECK(g_api->perception_events_drain(ctx, world, out.data(), 512, &n) == AGES_OK);
        out.resize(n);
        return out;
    }
    // One update where every line of sight is clear (or every one blocked).
    Events update(float dt, bool blocked = false, uint32_t* out_requests = nullptr)
    {
        const Requests r = begin(dt);
        if (out_requests) *out_requests = uint32_t(r.size());
        ages_envq_los_result one = {};
        one.hit = blocked ? 1u : 0u;
        return end(std::vector<ages_envq_los_result>(r.size(), one));
    }
    uint32_t known(ages_envq_listener l)
    {
        uint32_t n = 0;
        g_api->listener_known(ctx, world, l, nullptr, 0, &n);
        return n;
    }
    void push(const ages_envq_sense_event& e) { CHECK(g_api->sense_events_push(ctx, world, &e, 1) == AGES_OK); }
};

ages_envq_listener_config config_with(int32_t sense, uint32_t affiliation = AGES_ENVQ_DETECT_ALL)
{
    ages_envq_listener_config c = {};
    c.size = sizeof(c);
    c.version = AGES_ENVQ_LISTENER_CONFIG_VERSION;
    c.dominant_sense = -1;
    c.senses[sense].enabled = 1;
    c.senses[sense].affiliation = affiliation;
    return c;
}

ages_envq_sense_event event(int32_t kind, uint64_t instigator, ages_vec3 location)
{
    ages_envq_sense_event e = {};
    e.kind = kind;
    e.instigator = instigator;
    e.location = location;
    e.location2 = ages_vec3{FLT_MAX, FLT_MAX, FLT_MAX};
    e.strength = 1.0f;
    e.team = 2;
    return e;
}

bool sensed(const Events& e) { return e.size() == 1 && (e[0].flags & AGES_ENVQ_STIM_SENSED); }
bool lost(const Events& e) { return e.size() == 1 && !(e[0].flags & AGES_ENVQ_STIM_SENSED); }

void sight_cone_and_radius()
{
    Fixture f;
    f.entity(1, {0, 0, 0}, 1);
    f.entity(2, {10, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);
    f.listener(config_with(AGES_ENVQ_SENSE_SIGHT), 1, 1);
    uint32_t requests = 0;

    Events e = f.update(0.1f, false, &requests);
    CHECK(requests == 1 && sensed(e));
    CHECK(!e.empty() && e[0].entity == 2 && e[0].sense == AGES_ENVQ_SENSE_SIGHT && (e[0].flags & AGES_ENVQ_STIM_HOSTILE));
    CHECK(f.update(0.1f).empty());  // sight notifies on change only

    f.entity(2, {32, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);  // inside the lose radius
    CHECK(f.update(0.1f, false, &requests).empty() && requests == 1);
    f.entity(2, {36, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);  // beyond it
    e = f.update(0.1f, false, &requests);
    CHECK(requests == 0 && lost(e));
    f.entity(2, {32, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);  // outside the sight radius
    CHECK(f.update(0.1f, false, &requests).empty() && requests == 0);
    f.entity(2, {10, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);
    CHECK(sensed(f.update(0.1f)));
    f.entity(2, {-10, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);  // behind
    e = f.update(0.1f, false, &requests);
    CHECK(requests == 0 && lost(e));
    f.entity(2, {10, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);
    CHECK(sensed(f.update(0.1f)));
    CHECK(lost(f.update(0.1f, true)));  // a box in the way

    const uint64_t id = 2;
    f.update(0.1f);
    CHECK(g_api->entities_remove(f.ctx, f.world, &id, 1) == AGES_OK);
    e = f.drain();
    CHECK(e.size() == 1 && e[0].kind == AGES_ENVQ_PERCEPT_FORGOTTEN && e[0].entity == 2);
}

void sight_auto_success_and_host_visibility()
{
    {
        Fixture f;
        f.entity(1, {0, 0, 0}, 1);
        f.entity(2, {10, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);
        ages_envq_listener_config c = config_with(AGES_ENVQ_SENSE_SIGHT);
        c.senses[AGES_ENVQ_SENSE_SIGHT].auto_success_range = 2.0f;
        const ages_envq_listener l = f.listener(c, 1, 1);
        CHECK(sensed(f.update(0.1f)));
        ages_envq_listener_view view = {};
        view.listener = l;
        view.dir = ages_vec3{-1, 0, 0};
        CHECK(g_api->listeners_set_view(f.ctx, f.world, &view, 1) == AGES_OK);
        f.entity(2, {11, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);  // within 2 of where it was seen
        uint32_t requests = 1;
        CHECK(f.update(0.1f, false, &requests).empty() && requests == 0);
        f.entity(2, {20, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);
        CHECK(lost(f.update(0.1f)));
    }
    {
        Fixture f;
        f.entity(1, {0, 0, 0}, 1);
        f.entity(2, {10, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET | AGES_ENVQ_ENTITY_HOST_VISIBILITY);
        f.listener(config_with(AGES_ENVQ_SENSE_SIGHT), 1, 1);
        const Requests r = f.begin(0.1f);
        CHECK(r.size() == 1 && (r[0].flags & AGES_ENVQ_LOS_HOST_VISIBILITY) && r[0].target_entity == 2);
        ages_envq_los_result yes = {};
        yes.hit = 1;  // ignored: the host decides
        yes.visible = 1;
        yes.seen_location = ages_vec3{1, 2, 3};
        yes.strength = 0.5f;
        const Events e = f.end({yes});
        CHECK(sensed(e) && e[0].strength == 0.5f && e[0].stimulus_location.x == 1.0f);
    }
}

void sight_budget()
{
    Fixture f;
    ages_envq_listener_config c = config_with(AGES_ENVQ_SENSE_SIGHT);
    for (uint64_t i = 0; i < 64; ++i)  // all within the high importance distance
        f.entity(100 + i, {1.0f, 0.02f * float(i), 0.0f}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);
    for (uint64_t i = 0; i < 64; ++i) {
        f.entity(1 + i, {0, 0, 0}, 1);
        f.listener(c, 1 + i, 1);
    }
    // A dropped update keeps priorities: the same checks come first again.
    const Requests first = f.begin(0.1f);
    CHECK(g_api->perception_update_end(f.ctx, f.world, nullptr, 0) == AGES_OK);
    const Requests again = f.begin(0.1f);
    CHECK(first.size() == 10 && again.size() == 10);
    for (size_t i = 0; i < first.size() && i < again.size(); ++i)
        CHECK(first[i].listener.id == again[i].listener.id && first[i].target_entity == again[i].target_entity);
    CHECK(g_api->perception_update_end(f.ctx, f.world, nullptr, 0) == AGES_OK);

    std::set<std::pair<uint64_t, uint64_t>> seen;
    for (int update = 0; update < 410; ++update) {  // ceil(4096 / 10)
        const Requests r = f.begin(0.1f);
        CHECK(r.size() == 10);
        for (const auto& q : r) seen.insert({q.listener.id, q.target_entity});
        f.end(std::vector<ages_envq_los_result>(r.size(), ages_envq_los_result{}));
    }
    CHECK(seen.size() == 4096);
}

void hearing()
{
    Fixture f;
    f.entity(1, {0, 0, 0}, 1);
    f.entity(2, {20, 0, 0}, 2);
    f.entity(3, {20, 0, 0}, 1);
    f.listener(config_with(AGES_ENVQ_SENSE_HEARING, AGES_ENVQ_DETECT_ENEMIES), 1, 1);
    ages_envq_sense_event n = event(AGES_ENVQ_SENSE_EVENT_NOISE, 2, {20, 0, 0});

    f.push(n);
    CHECK(f.update(0.125f).empty());  // 5.9 delivers when the time has passed
    Events e = f.update(0.125f);
    CHECK(sensed(e) && e[0].sense == AGES_ENVQ_SENSE_HEARING && e[0].entity == 2);

    ages_envq_sense_event quiet = n, short_range = n, friendly = n;
    quiet.strength = 0.5f;  // 30 * 0.5 < 20
    short_range.range = 10.0f;
    friendly.team = 1;
    friendly.instigator = 3;
    f.push(quiet);
    f.push(short_range);
    f.push(friendly);
    CHECK(f.update(0.125f).empty() && f.update(0.125f).empty());

    Fixture slow(100.0f);  // 20 m takes 0.2 s
    slow.entity(1, {0, 0, 0}, 1);
    slow.entity(2, {20, 0, 0}, 2);
    slow.listener(config_with(AGES_ENVQ_SENSE_HEARING), 1, 1);
    slow.push(n);
    CHECK(slow.update(0.125f).empty() && slow.update(0.125f).empty());
    CHECK(sensed(slow.update(0.125f)));
}

void other_senses()
{
    Fixture f;
    f.entity(1, {0, 0, 0}, 1);
    f.entity(2, {10, 0, 0}, 2, 0, {2, 0, 0});
    ages_envq_listener_config c = config_with(AGES_ENVQ_SENSE_TEAM);
    for (int32_t s : {AGES_ENVQ_SENSE_DAMAGE, AGES_ENVQ_SENSE_TOUCH, AGES_ENVQ_SENSE_PREDICTION}) {
        c.senses[s].enabled = 1;
        c.senses[s].affiliation = AGES_ENVQ_DETECT_ALL;
    }
    c.dominant_sense = AGES_ENVQ_SENSE_DAMAGE;
    const ages_envq_listener l = f.listener(c, 1, 1);

    ages_envq_sense_event team = event(AGES_ENVQ_SENSE_EVENT_TEAM, 2, {10, 0, 0});
    team.team = 1;
    team.location2 = ages_vec3{5, 0, 0};
    team.range = 10.0f;
    team.age = 0.5f;
    f.push(team);
    Events e = f.update(0.1f);
    CHECK(sensed(e) && e[0].sense == AGES_ENVQ_SENSE_TEAM && e[0].age == 0.5f && e[0].receiver_location.x == 5.0f);

    ages_envq_sense_event damage = event(AGES_ENVQ_SENSE_EVENT_DAMAGE, 2, {1, 1, 0});
    damage.listener = l;
    damage.strength = 25.0f;
    f.push(damage);
    e = f.update(0.1f);
    CHECK(sensed(e) && e[0].strength == 25.0f && e[0].receiver_location.x == 1.0f
          && (e[0].flags & AGES_ENVQ_STIM_DOMINANT));

    ages_envq_sense_event touch = event(AGES_ENVQ_SENSE_EVENT_TOUCH, 2, {0.5f, 0, 0});
    touch.listener = l;
    f.push(touch);
    e = f.update(0.1f);
    CHECK(sensed(e) && e[0].sense == AGES_ENVQ_SENSE_TOUCH && e[0].strength == 1.0f);

    ages_envq_sense_event predict = event(AGES_ENVQ_SENSE_EVENT_PREDICTION, 2, {0, 0, 0});
    predict.listener = l;
    predict.range = 1.5f;  // seconds ahead
    f.push(predict);
    e = f.update(0.1f);
    CHECK(sensed(e) && e[0].sense == AGES_ENVQ_SENSE_PREDICTION && e[0].stimulus_location.x == 13.0f);

    CHECK(f.known(l) == 4);
    CHECK(g_api->listener_forget(f.ctx, f.world, l, 0) == AGES_OK);
    e = f.drain();
    CHECK(e.size() == 1 && e[0].kind == AGES_ENVQ_PERCEPT_FORGOTTEN && f.known(l) == 0);
}

void memory_expiry(uint32_t flags)
{
    Fixture f;
    f.entity(1, {0, 0, 0}, 1);
    f.entity(2, {10, 0, 0}, 2);
    ages_envq_listener_config c = config_with(AGES_ENVQ_SENSE_HOST);
    c.flags = flags;
    c.senses[AGES_ENVQ_SENSE_HOST].max_age = 1.0f;
    const ages_envq_listener l = f.listener(c, 1, 1);
    ages_envq_sense_event h = event(AGES_ENVQ_SENSE_EVENT_HOST, 2, {10, 0, 0});
    h.listener = l;
    h.sense = AGES_ENVQ_SENSE_HOST;
    f.push(h);
    CHECK(sensed(f.update(0.5f)));
    CHECK(f.update(0.5f).empty());
    const Events e = f.update(0.5f);
    CHECK(!e.empty() && (e[0].flags & AGES_ENVQ_STIM_EXPIRED) && !(e[0].flags & AGES_ENVQ_STIM_SENSED));
    if (flags & AGES_ENVQ_LISTENER_FORGET_STALE)
        CHECK(e.size() == 2 && e[1].kind == AGES_ENVQ_PERCEPT_FORGOTTEN && f.known(l) == 0);
    else
        CHECK(e.size() == 1 && f.known(l) == 1);
}

// 5.9 ConditionallyStoreSuccessfulStimulus, and FORGET_STALE only once no sense
// still holds a current stimulus.
void memory_rules()
{
    Fixture f;
    f.entity(1, {0, 0, 0}, 1);
    f.entity(2, {10, 0, 0}, 2);
    ages_envq_listener_config c = config_with(AGES_ENVQ_SENSE_HOST);
    c.flags = AGES_ENVQ_LISTENER_FORGET_STALE;
    c.senses[AGES_ENVQ_SENSE_HOST].max_age = 1.0f;
    c.senses[AGES_ENVQ_SENSE_TOUCH].enabled = 1;
    c.senses[AGES_ENVQ_SENSE_TOUCH].affiliation = AGES_ENVQ_DETECT_ALL;
    c.senses[AGES_ENVQ_SENSE_TEAM].enabled = 1;
    const ages_envq_listener l = f.listener(c, 1, 1);

    ages_envq_sense_event team = event(AGES_ENVQ_SENSE_EVENT_TEAM, 2, {10, 0, 0});
    team.team = 1;
    team.location2 = ages_vec3{0, 0, 0};
    f.push(team);
    f.update(0.1f);
    const auto team_strength = [&] {
        ages_envq_perception_event row = {};
        uint32_t n = 0;
        CHECK(g_api->listener_known(f.ctx, f.world, l, &row, 1, &n) == AGES_OK && n == 1);
        return row.strength;
    };
    team.strength = 0.5f;  // older and weaker: kept out
    team.age = 2.0f;
    f.push(team);
    f.update(0.1f);
    CHECK(team_strength() == 1.0f);
    team.strength = 3.0f;  // older but stronger
    f.push(team);
    f.update(0.1f);
    CHECK(team_strength() == 3.0f);

    ages_envq_sense_event h = event(AGES_ENVQ_SENSE_EVENT_HOST, 2, {10, 0, 0});
    h.listener = l;
    h.sense = AGES_ENVQ_SENSE_HOST;
    f.push(h);
    f.update(0.5f);
    f.update(0.5f);
    const Events e = f.update(0.5f);  // host expires; team and nothing else forgets
    CHECK(e.size() == 1 && (e[0].flags & AGES_ENVQ_STIM_EXPIRED) && f.known(l) == 2);
}

// Release timing for 64 listeners x 256 targets, one thread (reported, no bound).
void timing()
{
    Fixture f;
    const ages_envq_listener_config c = config_with(AGES_ENVQ_SENSE_SIGHT);
    for (uint64_t i = 0; i < 256; ++i)
        f.entity(1000 + i, {float(i % 16) * 3.0f - 20.0f, float(i / 16) * 3.0f - 20.0f, 0.0f}, 2,
                 AGES_ENVQ_ENTITY_SIGHT_TARGET);
    for (uint64_t i = 0; i < 64; ++i) {
        f.entity(1 + i, {float(i % 8) * 5.0f - 20.0f, float(i / 8) * 5.0f - 20.0f, 0.0f}, 1);
        f.listener(c, 1 + i, 1);
    }
    const auto start = std::chrono::steady_clock::now();
    const int updates = 200;
    for (int i = 0; i < updates; ++i) f.update(1.0f / 60.0f);
    const auto spent = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start);
    printf("envq perception timing: %.1f us per update_begin + update_end (64 x 256)\n", spent.count() / updates);
}

// Save with a line-of-sight request outstanding, wipe, load, answer it.
void state_round_trip()
{
    Fixture f;
    f.entity(1, {0, 0, 0}, 1);
    f.entity(2, {10, 0, 0}, 2, AGES_ENVQ_ENTITY_SIGHT_TARGET);
    const ages_envq_listener l = f.listener(config_with(AGES_ENVQ_SENSE_SIGHT), 1, 1);
    CHECK(sensed(f.update(0.1f)));
    const Requests r = f.begin(0.1f);
    CHECK(r.size() == 1);

    ages::envq::World& world = *f.ctx->world(f.world);
    test::Bytes bytes;
    const ages_writer writer = {&bytes, test::write_bytes};
    ages::BlobWriter w(ages::Host(test::host()), "envq", AGES_ENVQ_STATE_SCHEMA);
    CHECK(ages::envq::perception_save(world, w) == AGES_OK);
    CHECK(w.finish(&writer) == AGES_OK);

    CHECK(g_api->listener_destroy(f.ctx, f.world, l) == AGES_OK);
    ages::BlobReader reader;
    CHECK(reader.open(bytes.data(), bytes.size(), "envq") == AGES_OK);
    ages_state_chunk chunk;
    int chunks = 0;
    while (reader.next_chunk(&chunk)) {
        uint64_t id = 0;
        CHECK(ages::envq::perception_chunk_tag(chunk.tag) && reader.get(&id) == AGES_OK && id == f.world.id);
        CHECK(ages::envq::perception_load_chunk(world, chunk, reader) == AGES_OK);
        ++chunks;
    }
    CHECK(chunks == 4 && f.known(l) == 1);
    const Events e = f.end({ages_envq_los_result{1, 0, 0, {0, 0, 0}, 0}});
    CHECK(lost(e));  // it still knows it saw the target
}

}  // namespace

int main()
{
    g_desc = ages_plugin_get(AGES_ABI_MAJOR);
    g_api = static_cast<const ages_envq_api*>(g_desc->api);
    test::section("envq sight cone and radius", sight_cone_and_radius);
    test::section("envq sight auto success and host visibility", sight_auto_success_and_host_visibility);
    test::section("envq sight budget", sight_budget);
    test::section("envq hearing", hearing);
    test::section("envq team damage touch prediction", other_senses);
    test::section("envq memory expiry", [] {
        memory_expiry(0);
        memory_expiry(AGES_ENVQ_LISTENER_FORGET_STALE);
    });
    test::section("envq memory replace and forget rules", memory_rules);
    test::section("envq perception state", state_round_trip);
    test::section("envq perception timing", timing);
    if (test::g_live != 0) printf("AGES-FAIL envq perception leaks: %ld\n", test::g_live.load());
    return test::g_failures == 0 && test::g_live == 0 ? 0 : 1;
}
