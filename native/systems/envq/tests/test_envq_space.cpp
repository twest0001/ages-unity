// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Space invariance (DESIGN section 8): the same scene in Z-up/cm left-handed,
// Y-up/m left-handed and Y-up/m right-handed must give the results of the Z-up/m
// reference once mapped back, within 1e-4 relative. Items are matched by
// position, so ties may come out in another order.
#include <stdio.h>

#include "envq_test_common.hpp"

namespace {

bool near_rel(double a, double b)
{
    const double m = fabs(a) > 1.0 ? fabs(a) : 1.0;
    return fabs(a - b) <= 1e-4 * m;
}

// Canonical metres of a host position, without the toy world's snapping.
envq_toy_v back(const ages_space& s, ages_vec3 p)
{
    const double k = s.meters_per_unit;
    return envq_toy_vec(envq_toy_dot3(p, s.forward) * k, envq_toy_dot3(p, s.right) * k, envq_toy_dot3(p, s.up) * k);
}

bool near_v(const envq_toy_v& a, const envq_toy_v& b) { return near_rel(a.f, b.f) && near_rel(a.r, b.r) && near_rel(a.u, b.u); }

// Where a rotation points, in canonical axes.
envq_toy_v facing(const ages_space& s, ages_quat q)
{
    const ages_vec3 d = envq_toy_rotate(q, s.forward);
    return envq_toy_vec(envq_toy_dot3(d, s.forward), envq_toy_dot3(d, s.right), envq_toy_dot3(d, s.up));
}

bool run(const ages_space& space, const envqt::Case& c, std::vector<envqt::Outcome>* out)
{
    envqt::Fixture fx(space);
    if (!fx.ready() || fx.populate() < 0) {
        CHECK(false);
        return false;
    }
    const envqt::Variant v = {256, 0, 1, 0};
    return envqt::run_case(fx, c.build, AGES_ENVQ_RUN_ALL_MATCHING, 2, v, out);
}

struct Other {
    const char* name;
    ages_space space;
};

void compare_case(const envqt::Case& c, const Other (&others)[3])
{
    const ages_space ref_space = envqt::space_ref();
    std::vector<envqt::Outcome> ref, got;
    if (!run(ref_space, c, &ref)) return;
    for (const Other& o : others) {
        if (!run(o.space, c, &got)) return;
        for (size_t q = 0; q < ref.size(); ++q) {
            bool same = ref[q].status == got[q].status && ref[q].items.size() == got[q].items.size();
            std::vector<char> used(same ? got[q].items.size() : 0, 0);
            for (size_t i = 0; same && i < ref[q].items.size(); ++i) {
                const ages_envq_result_item& a = ref[q].items[i];
                bool found = false;
                for (size_t k = 0; k < got[q].items.size() && !found; ++k) {
                    const ages_envq_result_item& b = got[q].items[k];
                    if (used[k] || a.entity != b.entity || a.item_type != b.item_type) continue;
                    if (!near_v(back(ref_space, a.pos), back(o.space, b.pos)) || !near_rel(a.score, b.score)) continue;
                    if (!near_v(facing(ref_space, a.rot), facing(o.space, b.rot))) continue;
                    used[k] = 1;
                    found = true;
                }
                same = found;
            }
            if (!same)
                printf("  %s in %s, query %u: status %d/%d, %u/%u items\n", c.name, o.name, (unsigned)q,
                       (int)ref[q].status, (int)got[q].status, (unsigned)ref[q].items.size(),
                       (unsigned)got[q].items.size());
            CHECK(same);
        }
    }
}

// ---- perception: sight and hearing ---------------------------------------------
struct Percept {
    int32_t kind, sense;
    uint64_t entity;
    uint32_t flags;
    envq_toy_v at;
};

// The perceived generator: what the listener whose body is the querier knows.
void perceived_case(const ages_space* s, envq_h_template* t)
{
    ages_envq_generator_desc g = envq_h_gen(s, AGES_ENVQ_GEN_PERCEIVED, AGES_ENVQ_ITEM_ENTITY, AGES_ENVQ_CTX_QUERIER);
    g.category = -1; // every sense
    g.flags |= AGES_ENVQ_GEN_KNOWN_ACTORS;
    envqt::with_generator(g, t);
}

bool run_senses(const ages_space& space, std::vector<Percept>* out)
{
    out->clear();
    envqt::Fixture fx(space);
    if (!fx.ready() || fx.populate() < 0) {
        CHECK(false);
        return false;
    }
    // Targets: in view, behind the wall at 6 m forward, behind the listener.
    ages_envq_entity_desc targets[3] = {fx.entity(30, 4.0, 1.0, 0.0, 2), fx.entity(31, 8.0, 0.0, 0.0, 2),
                                        fx.entity(32, -6.0, 0.0, 0.0, 2)};
    for (ages_envq_entity_desc& t : targets) t.flags = AGES_ENVQ_ENTITY_SIGHT_TARGET;
    CHECK(fx.api->entities_upsert(fx.ctx, fx.world, targets, 3) == AGES_OK);

    const ages_envq_listener_config config = envq_h_listener_config(&fx.space, 5.0f);
    ages_envq_listener_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_ENVQ_LISTENER_DESC_VERSION;
    d.body = 1;
    d.team = 1;
    d.config = &config;
    ages_envq_listener listener = {};
    const ages_result r = fx.api->listener_create(fx.ctx, fx.world, &d, &listener);
    CHECK(r == AGES_OK);
    if (r != AGES_OK) return false;
    ages_envq_listener_view view;
    memset(&view, 0, sizeof view);
    view.listener = listener;
    view.eye = envq_toy_pos(&fx.space, 0.0, 0.0, 1.6);
    view.dir = envq_toy_dir(&fx.space, 1.0, 0.0, 0.0);
    CHECK(fx.api->listeners_set_view(fx.ctx, fx.world, &view, 1) == AGES_OK);

    ages_envq_sense_event noise;
    memset(&noise, 0, sizeof noise);
    noise.kind = AGES_ENVQ_SENSE_EVENT_NOISE;
    noise.instigator = 32;
    noise.location = envq_toy_pos(&fx.space, -6.0, 0.0, 0.0);
    noise.strength = 1.0f;
    noise.team = 2;
    CHECK(fx.api->sense_events_push(fx.ctx, fx.world, &noise, 1) == AGES_OK);

    std::vector<ages_envq_los_request> los(64);
    std::vector<ages_envq_los_result> answers(64);
    for (uint32_t frame = 0; frame < 30; ++frame) {
        uint32_t n = 0;
        CHECK(fx.api->perception_update_begin(fx.ctx, fx.world, 0.1f, los.data(), 64, &n) == AGES_OK);
        if (n > 64) return false;
        envq_toy_answer_los(&fx.toy[0], los.data(), n, answers.data());
        CHECK(fx.api->perception_update_end(fx.ctx, fx.world, answers.data(), n) == AGES_OK);
        ages_envq_perception_event events[32];
        uint32_t m = 0;
        do {
            CHECK(fx.api->perception_events_drain(fx.ctx, fx.world, events, 32, &m) >= 0);
            for (uint32_t i = 0; i < m && i < 32; ++i) {
                const ages_envq_perception_event& e = events[i];
                const Percept p = {e.kind, e.sense, e.entity, e.flags, back(fx.space, e.stimulus_location)};
                out->push_back(p);
            }
        } while (m == 32);
    }
    // Items of a query over that memory, kept as rows of kind 0.
    std::vector<envqt::Outcome> perceived;
    const envqt::Variant v = {256, 0, 1, 0};
    if (!envqt::run_case(fx, perceived_case, AGES_ENVQ_RUN_ALL_MATCHING, 1, v, &perceived)) return false;
    CHECK(!perceived[0].items.empty());
    for (const ages_envq_result_item& item : perceived[0].items) {
        const Percept p = {0, -1, item.entity, 0, back(fx.space, item.pos)};
        out->push_back(p);
    }
    return true;
}

void compare_senses(const Other (&others)[3])
{
    std::vector<Percept> ref, got;
    if (!run_senses(envqt::space_ref(), &ref)) return;
    CHECK(!ref.empty());
    for (const Other& o : others) {
        if (!run_senses(o.space, &got)) return;
        bool same = ref.size() == got.size();
        for (size_t i = 0; same && i < ref.size(); ++i)
            same = ref[i].kind == got[i].kind && ref[i].sense == got[i].sense && ref[i].entity == got[i].entity
                   && ref[i].flags == got[i].flags && near_v(ref[i].at, got[i].at);
        if (!same) printf("  perception in %s: %u/%u events\n", o.name, (unsigned)ref.size(), (unsigned)got.size());
        CHECK(same);
    }
}

} // namespace

int main()
{
    const Other others[3] = {
        {"Z-up cm left-handed", envqt::space_zup_cm_left()},
        {"Y-up m left-handed", envqt::space_yup_m_left()},
        {"Y-up m right-handed", envqt::space_yup_m_right()},
    };
    char label[96];
    for (uint32_t i = 0; i < envqt::kCaseCount; ++i) {
        const envqt::Case& c = envqt::kCases[i];
        snprintf(label, sizeof label, "envq space %s", c.name);
        test::section(label, [&] { compare_case(c, others); });
    }
    test::section("envq space sight and hearing", [&] { compare_senses(others); });
    return test::g_failures ? 1 : 0;
}
