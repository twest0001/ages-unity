// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Hostile input with fixed seeds: world and entity descs, template descs, run
// descs, step packets and host results, listener configs and sense events, and
// damaged state blobs. Never a crash or a sanitizer report; every rejection is
// an AGES_ERR_*. Each section also requires that some input was accepted, so a
// library that refuses everything does not pass.
//
// The fuzzer only damages values: every pointer it passes is valid and every
// count either fits its array or is beyond the library's documented limit.
#include <stddef.h>
#include <stdio.h>

#include "envq_test_common.hpp"

namespace {

using test::Random;

bool known(ages_result r) { return r == AGES_OK || (r <= AGES_ERR_INVALID_ARG && r >= AGES_ERR_INTERNAL); }
#define ENVQ_KNOWN(expr) CHECK(known(expr))

float wild(Random& r)
{
    switch (r.below(10)) {
    case 0: return 0.0f;
    case 1: return 1.0f;
    case 2: return -1.0f;
    case 3: return 1.0e-30f;
    case 4: return 1.0e30f;
    case 5: return __builtin_nanf("");
    case 6: return __builtin_huge_valf();
    case 7: return -__builtin_huge_valf();
    default: return r.range(-100.0f, 100.0f);
    }
}

ages_vec3 wild_vec(Random& r)
{
    ages_vec3 v = {};
    v.x = wild(r);
    v.y = wild(r);
    v.z = wild(r);
    return v;
}

ages_vec3 mild_vec(Random& r)
{
    ages_vec3 v = {};
    v.x = r.range(-20.0f, 20.0f);
    v.y = r.range(-20.0f, 20.0f);
    v.z = r.range(-2.0f, 2.0f);
    return v;
}

uint32_t wild_word(Random& r)
{
    static const uint32_t words[] = {0, 1, 2, 3, 4, 7, 9, 10, 16, 17, 64, 255, 65536,
                                     0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu};
    const uint32_t pick = r.below(4);
    if (pick == 0) return static_cast<uint32_t>(r.u64());
    if (pick == 1) {
        const float f = wild(r);
        uint32_t u = 0;
        memcpy(&u, &f, 4);
        return u;
    }
    return words[r.below((uint32_t)(sizeof words / sizeof words[0]))];
}

// Overwrites one aligned word inside [data, data + size).
void smash(Random& r, void* data, size_t size)
{
    const uint32_t w = wild_word(r);
    memcpy(static_cast<uint8_t*>(data) + 4 * r.below((uint32_t)(size / 4)), &w, 4);
}

// ---- worlds and entities ------------------------------------------------------
void fuzz_world()
{
    envqt::Fixture fx(envqt::space_ref());
    CHECK(fx.ready() && fx.populate() == AGES_OK);
    if (!fx.ready()) return;
    Random r(11);
    uint32_t accepted = 0;
    for (uint32_t i = 0; i < 4000; ++i) {
        ages_envq_world_desc d;
        memset(&d, 0, sizeof d);
        d.size = r.below(8) ? (uint32_t)sizeof d : r.below(200);
        d.version = r.below(8) ? AGES_ENVQ_WORLD_DESC_VERSION : r.below(4);
        d.cell_size = r.below(2) ? 4.0f : wild(r);
        d.entity_capacity = r.below(1000);
        d.query_capacity = r.below(100);
        d.listener_capacity = r.below(100);
        d.event_capacity = r.below(100);
        d.max_queries_per_frame = wild_word(r);
        d.seed = r.u64();
        d.perception_aging_rate = r.below(2) ? 0.0f : wild(r);
        d.speed_of_sound = r.below(2) ? 0.0f : wild(r);
        d.max_los_per_update = r.below(1000);
        ages_envq_world w = {};
        const ages_result made = fx.api->world_create(fx.ctx, &d, &w);
        ENVQ_KNOWN(made);
        if (made == AGES_OK) ENVQ_KNOWN(fx.api->world_destroy(fx.ctx, w));

        ages_envq_entity_desc e[3];
        for (ages_envq_entity_desc& x : e) {
            x = fx.entity(r.below(40), r.range(-9.0f, 9.0f), r.range(-9.0f, 9.0f), 0.0, r.below(4));
            if (r.below(4) == 0) smash(r, &x, sizeof x);
        }
        const ages_result up = fx.api->entities_upsert(fx.ctx, fx.world, e, 1 + r.below(3));
        ENVQ_KNOWN(up);
        if (up == AGES_OK) ++accepted;
        const uint64_t gone[2] = {r.below(40), r.u64()};
        ENVQ_KNOWN(fx.api->entities_remove(fx.ctx, fx.world, gone, r.below(3)));
        ages_envq_entity_motion m;
        memset(&m, 0, sizeof m);
        m.id = r.below(40);
        m.pos = wild_vec(r);
        m.velocity = wild_vec(r);
        m.rot.w = wild(r);
        ENVQ_KNOWN(fx.api->entities_set_motion(fx.ctx, fx.world, &m, 1));

        ages_envq_tag_def tags[3];
        for (ages_envq_tag_def& t : tags) {
            t.id = r.below(12);
            t.parent_id = r.below(12);
        }
        ENVQ_KNOWN(fx.api->tags_define(fx.ctx, fx.world, tags, r.below(4)));
        ages_envq_attitude a = {};
        a.team_a = r.below(300);
        a.team_b = r.below(300);
        a.attitude = (int32_t)r.below(5) - 1;
        ENVQ_KNOWN(fx.api->attitudes_set(fx.ctx, fx.world, &a, r.below(2)));
    }
    CHECK(accepted > 0);
    const ages_envq_entity_desc good = fx.entity(1, 0.0, 0.0, 0.0, 1);
    CHECK(fx.api->entities_upsert(fx.ctx, fx.world, &good, 1) == AGES_OK);
}

// One frame of stepping with made-up host results.
void frame_with_noise(envqt::Fixture& fx, Random& r)
{
    uint32_t slots = 0;
    const ages_result begun = fx.api->query_frame_begin(fx.ctx, fx.world, &slots);
    ENVQ_KNOWN(begun);
    if (begun != AGES_OK) return;
    CHECK(slots <= envqt::kSlots);
    if (slots <= envqt::kSlots && slots > 0) {
        ages_envq_step_packet p;
        memset(&p, 0, sizeof p);
        p.size = sizeof p;
        p.version = AGES_ENVQ_STEP_PACKET_VERSION;
        p.world = fx.world;
        p.request_capacity = 32;
        p.requests.data = fx.requests.data();
        p.requests.count = (uint64_t)slots * 32;
        p.requests.stride = sizeof(ages_envq_host_request);
        p.request_counts.data = fx.counts.data();
        p.request_counts.count = slots;
        p.request_counts.stride = sizeof(uint32_t);
        p.results.data = fx.results.data();
        p.results.count = (uint64_t)slots * 32;
        p.results.stride = sizeof(ages_envq_host_result);
        for (uint32_t round = 0; round < 6; ++round) {
            p.round = round;
            ENVQ_KNOWN(fx.api->query_step_range(fx.ctx, &p, 0, slots));
            for (uint32_t i = 0; i < slots * 32; ++i) {
                ages_envq_host_result& res = fx.results[i];
                res.hit = r.below(3);
                res.flags = r.below(4);
                res.pos = r.below(8) ? mild_vec(r) : wild_vec(r);
                res.value = r.below(4) ? r.range(0.0f, 50.0f) : wild(r);
            }
        }
    }
    uint32_t finished = 0;
    ENVQ_KNOWN(fx.api->query_frame_end(fx.ctx, fx.world, &finished));
    ages_envq_query_event events[16];
    uint32_t n = 0;
    ENVQ_KNOWN(fx.api->query_events_drain(fx.ctx, fx.world, events, 16, &n));
}

ages_envq_run_desc plain_run(const envqt::Fixture& fx, uint64_t template_id)
{
    ages_envq_run_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_ENVQ_RUN_DESC_VERSION;
    d.template_id = template_id;
    d.mode = AGES_ENVQ_RUN_ALL_MATCHING;
    d.querier = 1;
    d.querier_rot = envq_toy_yaw(&fx.space, 0.0);
    return d;
}

// ---- templates ------------------------------------------------------------------
void fuzz_templates()
{
    envqt::Fixture fx(envqt::space_ref());
    CHECK(fx.ready() && fx.populate() == AGES_OK);
    if (!fx.ready()) return;
    Random r(22);
    uint8_t junk[64];
    for (uint8_t& b : junk) b = static_cast<uint8_t>(r.u64());
    uint32_t accepted = 0;
    for (uint32_t i = 0; i < 100000; ++i) {
        envq_h_template t;
        memset(&t, 0, sizeof t);
        envqt::kCases[r.below(envqt::kCaseCount)].build(&fx.space, &t);
        const uint32_t edits = 1 + r.below(4);
        for (uint32_t e = 0; e < edits; ++e) {
            switch (r.below(5)) {
            case 0: smash(r, &t.gens[r.below(t.desc.generator_count < 4 ? t.desc.generator_count : 4u)], sizeof t.gens[0]); break;
            case 1: // up to the tag query pointer
                smash(r, &t.tests[r.below(4)], offsetof(ages_envq_test_desc, tag_query));
                break;
            case 2: smash(r, &t.options[0], sizeof t.options[0]); break;
            case 3: {
                // Within the arrays here, or past every documented limit.
                const uint32_t which = r.below(3);
                uint32_t* count = which == 0 ? &t.desc.option_count
                                  : which == 1 ? &t.desc.generator_count
                                               : &t.desc.test_count;
                const uint32_t room = which == 2 ? 16u : 4u;
                *count = r.below(2) ? r.below(room + 1) : 65u + r.below(1000);
                break;
            }
            default: t.desc.max_items = wild_word(r); break;
            }
        }
        // Keep accepted templates small enough to run.
        if (t.desc.max_items == 0 || (t.desc.max_items > 256 && t.desc.max_items <= (1u << 20)))
            t.desc.max_items = 1 + r.below(256);
        for (ages_envq_test_desc& row : t.tests) {
            row.tag_query = junk;
            row.tag_query_size = r.below((uint32_t)sizeof junk + 1);
        }
        const ages_result reg = fx.api->template_register(fx.ctx, 1, &t.desc);
        ENVQ_KNOWN(reg);
        if (reg != AGES_OK) continue;
        ages_envq_template_info info;
        memset(&info, 0, sizeof info);
        info.size = sizeof info;
        info.version = AGES_ENVQ_TEMPLATE_INFO_VERSION;
        CHECK(fx.api->template_info(fx.ctx, 1, &info) == AGES_OK);
        if (accepted++ % 50 != 0) continue;
        const ages_envq_run_desc d = plain_run(fx, 1);
        ages_envq_query q = {};
        const ages_result run = fx.api->query_run(fx.ctx, fx.world, &d, &q);
        ENVQ_KNOWN(run);
        for (uint32_t f = 0; f < 3 && run == AGES_OK; ++f) frame_with_noise(fx, r);
        if (run == AGES_OK) ENVQ_KNOWN(fx.api->query_release(fx.ctx, fx.world, q));
        ENVQ_KNOWN(fx.api->template_unregister(fx.ctx, 1));
    }
    CHECK(accepted > 100);
}

// ---- run descs and handles ----------------------------------------------------
void fuzz_runs()
{
    envqt::Fixture fx(envqt::space_ref());
    CHECK(fx.ready() && fx.populate() == AGES_OK);
    if (!fx.ready()) return;
    envq_h_template cover, flee;
    CHECK(fx.api->template_register(fx.ctx, 1, envq_h_cover(&fx.space, &cover)) == AGES_OK);
    CHECK(fx.api->template_register(fx.ctx, 2, envq_h_flee(&fx.space, &flee)) == AGES_OK);
    Random r(33);
    ages_envq_query live[envqt::kSlots] = {};
    uint32_t accepted = 0;
    for (uint32_t i = 0; i < 5000; ++i) {
        ages_envq_param params[4];
        for (ages_envq_param& p : params) {
            p.name = r.below(8);
            p.value = wild(r);
        }
        ages_envq_context_value ctxv[4];
        memset(ctxv, 0, sizeof ctxv);
        for (ages_envq_context_value& c : ctxv) {
            c.context = r.below(2) ? ENVQ_H_CTX_THREAT : r.below(20);
            c.flags = r.below(8);
            c.entity = r.below(20);
            c.pos = r.below(4) ? mild_vec(r) : wild_vec(r);
            c.rot.w = r.below(4) ? 1.0f : wild(r);
        }
        ages_envq_run_desc d = plain_run(fx, 1 + r.below(2));
        d.params = params;
        d.contexts = ctxv;
        d.param_count = r.below(5);
        d.context_count = r.below(5);
        if (r.below(8) == 0) d.param_count = 65u + r.below(1000);
        if (r.below(8) == 0) d.context_count = 4097u + r.below(1000);
        if (r.below(3) == 0) smash(r, &d, offsetof(ages_envq_run_desc, param_count));
        const uint32_t at = r.below(envqt::kSlots);
        if (live[at].id) ENVQ_KNOWN(fx.api->query_release(fx.ctx, fx.world, live[at]));
        live[at].id = AGES_NULL_ID;
        ages_envq_query q = {};
        const ages_result run = fx.api->query_run(fx.ctx, fx.world, &d, &q);
        ENVQ_KNOWN(run);
        if (run == AGES_OK) {
            live[at] = q;
            ++accepted;
        }
        if (r.below(4) == 0) frame_with_noise(fx, r);

        ages_envq_query any = {};
        any.id = r.below(2) ? r.u64() : live[r.below(envqt::kSlots)].id;
        ages_envq_result_item items[8];
        uint32_t n = 0;
        ENVQ_KNOWN(fx.api->query_results(fx.ctx, fx.world, any, items, r.below(9), &n));
        if (r.below(8) == 0) ENVQ_KNOWN(fx.api->query_abort(fx.ctx, fx.world, any));
    }
    CHECK(accepted > 0);

    // Step packets that lie about sizes, versions, handles and ranges.
    for (uint32_t i = 0; i < 2000; ++i) {
        uint32_t slots = 0;
        if (fx.api->query_frame_begin(fx.ctx, fx.world, &slots) != AGES_OK) break;
        ages_envq_step_packet p;
        memset(&p, 0, sizeof p);
        p.size = r.below(4) ? (uint32_t)sizeof p : r.below(200);
        p.version = r.below(4) ? AGES_ENVQ_STEP_PACKET_VERSION : r.below(4);
        p.world = fx.world;
        if (r.below(8) == 0) p.world.id = r.u64();
        p.request_capacity = r.below(33);
        p.item_budget = wild_word(r);
        p.round = r.below(3);
        p.requests.data = r.below(8) ? fx.requests.data() : nullptr;
        p.requests.count = r.below(envqt::kSlots * 32 + 1);
        p.requests.stride = r.below(8) ? (uint32_t)sizeof(ages_envq_host_request) : 0;
        p.request_counts.data = r.below(8) ? fx.counts.data() : nullptr;
        p.request_counts.count = r.below(envqt::kSlots + 1);
        p.request_counts.stride = r.below(8) ? (uint32_t)sizeof(uint32_t) : 0;
        p.results.data = r.below(8) ? fx.results.data() : nullptr;
        p.results.count = r.below(envqt::kSlots * 32 + 1);
        p.results.stride = r.below(8) ? (uint32_t)sizeof(ages_envq_host_result) : 0;
        ENVQ_KNOWN(fx.api->query_step_range(fx.ctx, &p, r.below(10), r.below(10)));
        uint32_t finished = 0;
        ENVQ_KNOWN(fx.api->query_frame_end(fx.ctx, fx.world, &finished));
        ages_envq_query_event events[16];
        uint32_t n = 0;
        ENVQ_KNOWN(fx.api->query_events_drain(fx.ctx, fx.world, events, 16, &n));
    }
}

// ---- perception -----------------------------------------------------------------
void fuzz_perception()
{
    envqt::Fixture fx(envqt::space_ref());
    CHECK(fx.ready() && fx.populate() == AGES_OK);
    if (!fx.ready()) return;
    Random r(44);
    ages_envq_listener live[8] = {};
    uint32_t accepted = 0;
    std::vector<ages_envq_los_request> los(64);
    std::vector<ages_envq_los_result> answers(64);
    for (uint32_t i = 0; i < 4000; ++i) {
        ages_envq_listener_config config = envq_h_listener_config(&fx.space, 2.0f);
        for (uint32_t e = r.below(3); e > 0; --e) smash(r, &config, sizeof config);
        ages_envq_listener_desc d;
        memset(&d, 0, sizeof d);
        d.size = sizeof d;
        d.version = AGES_ENVQ_LISTENER_DESC_VERSION;
        d.body = r.below(20);
        d.team = r.below(300);
        d.config = &config;
        const uint32_t at = r.below(8);
        if (live[at].id) ENVQ_KNOWN(fx.api->listener_destroy(fx.ctx, fx.world, live[at]));
        live[at].id = AGES_NULL_ID;
        ages_envq_listener made = {};
        const ages_result created = fx.api->listener_create(fx.ctx, fx.world, &d, &made);
        ENVQ_KNOWN(created);
        if (created == AGES_OK) {
            live[at] = made;
            ++accepted;
        }
        ages_envq_listener any = {};
        any.id = r.below(4) ? live[r.below(8)].id : r.u64();
        ENVQ_KNOWN(fx.api->listener_configure(fx.ctx, fx.world, any, r.below(300), r.below(2) ? &config : nullptr));

        ages_envq_listener_view view;
        memset(&view, 0, sizeof view);
        view.listener = any;
        view.eye = r.below(4) ? mild_vec(r) : wild_vec(r);
        view.dir = wild_vec(r);
        ENVQ_KNOWN(fx.api->listeners_set_view(fx.ctx, fx.world, &view, 1));

        ages_envq_sense_event ev;
        memset(&ev, 0, sizeof ev);
        ev.kind = (int32_t)r.below(8);
        ev.instigator = r.below(20);
        ev.listener = any;
        ev.location = r.below(4) ? mild_vec(r) : wild_vec(r);
        ev.location2 = mild_vec(r);
        ev.strength = wild(r);
        ev.range = wild(r);
        ev.team = r.below(300);
        ev.sense = (int32_t)r.below(10) - 1;
        ev.age = wild(r);
        ev.flags = r.below(3);
        ENVQ_KNOWN(fx.api->sense_events_push(fx.ctx, fx.world, &ev, 1));

        uint32_t n = 0;
        const ages_result begun =
            fx.api->perception_update_begin(fx.ctx, fx.world, r.below(8) ? 0.1f : wild(r), los.data(), 64, &n);
        ENVQ_KNOWN(begun);
        if (begun == AGES_OK) {
            CHECK(n <= 64);
            for (ages_envq_los_result& a : answers) {
                a.hit = r.below(3);
                a.visible = r.below(3);
                a.hit_entity = r.below(20);
                a.seen_location = wild_vec(r);
                a.strength = wild(r);
            }
            ENVQ_KNOWN(fx.api->perception_update_end(fx.ctx, fx.world, answers.data(), r.below(4) ? n : r.below(65)));
        }
        ages_envq_perception_event rows[16];
        uint32_t m = 0;
        ENVQ_KNOWN(fx.api->perception_events_drain(fx.ctx, fx.world, rows, 16, &m));
        ENVQ_KNOWN(fx.api->listener_known(fx.ctx, fx.world, any, rows, r.below(17), &m));
        if (r.below(8) == 0) ENVQ_KNOWN(fx.api->listener_forget(fx.ctx, fx.world, any, r.below(20)));
    }
    CHECK(accepted > 0);
}

// ---- state blobs ------------------------------------------------------------------
void fuzz_state()
{
    envqt::Fixture fx(envqt::space_ref());
    CHECK(fx.ready() && fx.populate() == AGES_OK);
    if (!fx.ready()) return;
    envq_h_template cover, flee;
    envq_h_cover(&fx.space, &cover);
    envq_h_flee(&fx.space, &flee);
    CHECK(fx.api->template_register(fx.ctx, 1, &cover.desc) == AGES_OK);
    CHECK(fx.api->template_register(fx.ctx, 2, &flee.desc) == AGES_OK);
    for (uint32_t i = 0; i < 4; ++i) {
        const ages_envq_run_desc d = plain_run(fx, 1 + i % 2);
        ages_envq_query q = {};
        CHECK(fx.api->query_run(fx.ctx, fx.world, &d, &q) == AGES_OK);
    }
    Random r(55);
    frame_with_noise(fx, r); // leaves queries part way through

    const test::Bytes blob = test::save_state(fx.desc, fx.ctx);
    CHECK(blob.size() >= sizeof(ages_state_header));
    uint32_t loaded = 0;
    for (uint32_t i = 0; i < 3000; ++i) {
        test::Bytes bad = i == 0 ? blob : test::mutate(blob, r);
        if (i != 0 && r.below(2)) test::reseal(bad);
        ages_plugin_ctx* other = nullptr;
        CHECK(fx.desc->init(&fx.host, &other) == AGES_OK);
        if (!other) return;
        CHECK(fx.api->template_register(other, 1, &cover.desc) == AGES_OK);
        CHECK(fx.api->template_register(other, 2, &flee.desc) == AGES_OK);
        const ages_result res = fx.desc->state_load(other, bad.data(), bad.size());
        ENVQ_KNOWN(res);
        if (i == 0) CHECK(res == AGES_OK);
        if (res == AGES_OK) {
            ++loaded;
            ages_plugin_ctx* const mine = fx.ctx;
            fx.ctx = other;
            frame_with_noise(fx, r);
            fx.ctx = mine;
        }
        fx.desc->shutdown(other);
    }
    CHECK(loaded > 0);
}

} // namespace

int main()
{
    test::g_quiet = true; // rejected templates log an error each
    test::section("envq fuzz world", fuzz_world);
    test::section("envq fuzz templates", fuzz_templates);
    test::section("envq fuzz runs", fuzz_runs);
    test::section("envq fuzz perception", fuzz_perception);
    test::section("envq fuzz state", fuzz_state);
    test::section("envq fuzz no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
