// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Contact and probe begin/end pair up exactly, sleep and wake are reported, and
// contacts_get is ordered.
#include "solver_scene.hpp"

using namespace test;

struct Log {
    ages_phys_event events[8192];
    uint32_t count = 0;
    void drain(const Phys& p, ages_phys_world w)
    {
        uint32_t got = 0, remaining = 0;
        CHECK_OK(p.api->events_drain(p.ctx, w, events + count, 8192 - count, &got, &remaining));
        CHECK(remaining == 0);
        count += got;
    }
    uint32_t of(int32_t kind, ages_phys_body body = {}) const
    {
        uint32_t n = 0;
        for (uint32_t i = 0; i < count; ++i)
            if (events[i].kind == kind && (!body.id || events[i].body0.id == body.id || events[i].body1.id == body.id))
                ++n;
        return n;
    }
    // Every pair alternates begin, end, begin...; returns the pairs still open.
    uint32_t open_pairs(int32_t begin, int32_t end) const
    {
        uint32_t open = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const ages_phys_event& e = events[i];
            if (e.kind != begin && e.kind != end) continue;
            CHECK(uint32_t(e.body0.id) < uint32_t(e.body1.id));   // ordered by id
            int state = 0;
            for (uint32_t j = 0; j < i; ++j) {
                const ages_phys_event& o = events[j];
                if (o.body0.id != e.body0.id || o.body1.id != e.body1.id || o.shape0 != e.shape0 ||
                    o.shape1 != e.shape1)
                    continue;
                if (o.kind == begin) state = 1;
                if (o.kind == end) state = 0;
            }
            CHECK(state == (e.kind == begin ? 0 : 1));
            open += e.kind == begin ? 1u : uint32_t(-1);
        }
        return open;
    }
};

static ages_phys_body notify_floor(const Phys& p, ages_phys_world w)
{
    ages_phys_shape_desc s = p.box(10, 0.5f, 10);
    s.flags |= AGES_PHYS_SHAPE_NOTIFY;
    return p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, -0.5f, 0), s);
}

static void teleport(const Phys& p, ages_phys_world w, ages_phys_body b, ages_vec3 to)
{
    ages_phys_body_cmd c = p.cmd(b, AGES_PHYS_CMD_SET_TRANSFORM);
    c.p = to;
    p.apply(w, c);
}

static void contact_sleep_wake(const ages_space& space)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    // No restitution, so the box lands once and stays.
    ages_phys_material dead = {};
    dead.size = sizeof(dead);
    dead.version = AGES_PHYS_MATERIAL_VERSION;
    dead.friction = 0.5f;
    dead.density = 1000;
    dead.sleep_linear_threshold = dead.sleep_angular_threshold = -1;
    dead.sleep_counter_threshold = -1;
    CHECK_OK(p.api->material_set(p.ctx, 1, &dead));
    ages_phys_shape_desc ground = p.box(10, 0.5f, 10);
    ground.flags |= AGES_PHYS_SHAPE_NOTIFY;
    ground.material_id = 1;
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, -0.5f, 0), ground);
    ages_phys_shape_desc cube = p.box(0.25f, 0.25f, 0.25f);
    cube.material_id = 1;
    const ages_phys_body box = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(0, 1, 0), cube);
    Log log;
    for (int i = 0; i < 120; ++i) {
        p.step(w);
        log.drain(p, w);
    }
    CHECK(log.of(AGES_PHYS_EVENT_CONTACT_BEGIN) == 1);
    CHECK(log.of(AGES_PHYS_EVENT_CONTACT_END) == 0);
    CHECK(log.of(AGES_PHYS_EVENT_BODY_SLEEP, box) == 1);
    CHECK(log.of(AGES_PHYS_EVENT_BODY_WAKE) == 0);
    for (uint32_t i = 0; i < log.count; ++i) {
        const ages_phys_event& e = log.events[i];
        if (e.kind != AGES_PHYS_EVENT_CONTACT_BEGIN) continue;
        CHECK(e.impulse > 0);
        CHECK_NEAR(p.up_of(e.position), 0, 0.05);
        CHECK_NEAR(fabs(dot(e.normal, p.host.space.up)), 1, 1e-3);
    }

    ages_phys_body_cmd c = p.cmd(box, AGES_PHYS_CMD_ADD_IMPULSE);
    c.v = p.ruf(0, 4.0f * 125, 0);   // 125 kg box: 4 m/s upward
    p.apply(w, c);
    for (int i = 0; i < 240; ++i) {
        p.step(w);
        log.drain(p, w);
    }
    CHECK(log.of(AGES_PHYS_EVENT_BODY_WAKE, box) == 1);
    CHECK(log.of(AGES_PHYS_EVENT_BODY_SLEEP, box) == 2);
    CHECK(log.of(AGES_PHYS_EVENT_CONTACT_END) >= 1);
    CHECK(log.open_pairs(AGES_PHYS_EVENT_CONTACT_BEGIN, AGES_PHYS_EVENT_CONTACT_END) == 1);

    // Destroying a touching body ends the contact.
    CHECK_OK(p.api->bodies_destroy(p.ctx, w, &box, 1));
    log.drain(p, w);
    CHECK(log.open_pairs(AGES_PHYS_EVENT_CONTACT_BEGIN, AGES_PHYS_EVENT_CONTACT_END) == 0);
}

static void probes(const ages_space& space)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    ages_phys_shape_desc volume = p.box(1, 0.25f, 1);
    volume.flags = AGES_PHYS_SHAPE_PROBE;
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, 1, 0), volume);
    const ages_phys_body ball = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(0, 3, 0), p.sphere(0.25f));
    Log log;
    for (int i = 0; i < 90; ++i) {
        p.step(w);
        log.drain(p, w);
    }
    CHECK(p.up_of(p.state(w, ball).transform.pos) < 0);   // not pushed
    CHECK(log.of(AGES_PHYS_EVENT_PROBE_BEGIN) == 1);
    CHECK(log.of(AGES_PHYS_EVENT_PROBE_END) == 1);
    CHECK(log.of(AGES_PHYS_EVENT_CONTACT_BEGIN) == 0);
    CHECK(log.open_pairs(AGES_PHYS_EVENT_PROBE_BEGIN, AGES_PHYS_EVENT_PROBE_END) == 0);
}

// Many bodies: the begin/end stream stays consistent while they tumble, and
// ends with exactly the pairs that still touch.
static void pile_pairs(const ages_space& space)
{
    Phys p(space);
    register_geometry(p);
    const ages_phys_world w = p.world();
    notify_floor(p, w);
    ages_phys_body bodies[48];
    for (int i = 0; i < 48; ++i) {
        ages_phys_shape_desc s = mixed_shape(p, i);
        s.flags |= AGES_PHYS_SHAPE_NOTIFY;
        const float right = float(i % 3) * 0.5f - 0.5f + 0.03f * float(i % 5);
        const float forward = float((i / 3) % 3) * 0.5f - 0.5f + 0.02f * float(i % 7);
        bodies[i] = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(right, 0.5f + 0.7f * float(i / 9), forward), s);
    }
    static Log log;
    log.count = 0;
    for (int i = 0; i < 300; ++i) {
        p.step(w);
        log.drain(p, w);
        if (i == 150) teleport(p, w, bodies[0], p.ruf(6, 0.5f, 6));
    }
    const uint32_t open = log.open_pairs(AGES_PHYS_EVENT_CONTACT_BEGIN, AGES_PHYS_EVENT_CONTACT_END);

    static ages_phys_contact contacts[512];
    uint32_t count = 0;
    CHECK_OK(p.api->contacts_get(p.ctx, w, contacts, 512, &count));
    CHECK(count > 20 && count <= 512);
    for (uint32_t i = 0; i < count; ++i) {
        const ages_phys_contact& c = contacts[i];
        CHECK(uint32_t(c.body0.id) < uint32_t(c.body1.id));
        CHECK(c.point_count > 0);
        if (!i) continue;
        const ages_phys_contact& o = contacts[i - 1];
        CHECK(uint32_t(o.body0.id) < uint32_t(c.body0.id) ||
              (o.body0.id == c.body0.id && uint32_t(o.body1.id) <= uint32_t(c.body1.id)));
    }
    CHECK(open == count);
}

int main()
{
    contact_sleep_wake(space_ue());
    contact_sleep_wake(space_unity());
    probes(space_godot());
    pile_pairs(space_cli());
    printf("AGES-PASS ages_phys_solver_events\n");
    return 0;
}
