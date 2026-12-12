// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh plugin, save again: the same bytes, the same handles
// and the same outputs, with the rigs registered before or after the load.
#include "synthetic_rig.hpp"

namespace {

struct World {
    test::SyntheticRig a = test::small_rig(), b = test::large_rig();
    test::Plugin p;
    test::Bytes blob_a, blob_b;
    std::vector<ages_facerig_instance> live;

    World()
    {
        blob_a = p.cook(a.desc());
        blob_b = p.cook(b.desc());
        CHECK(p.add(1, blob_a) == AGES_OK);
        CHECK(p.add(2, blob_b) == AGES_OK);
        test::Random rng(3);
        for (int i = 0; i < 8; ++i) {
            const ages_asset_id rig = i % 2 ? 2 : 1;
            const ages_facerig_instance h = p.create(rig, uint32_t(i % 3), 100u + uint32_t(i));
            const int32_t kind = i % 3 == 0 ? AGES_FACERIG_KIND_GUI_CONTROL : AGES_FACERIG_KIND_RAW_CONTROL;
            for (uint16_t c = 0; c < 2; ++c) p.set(h, kind, c, rng.range(0.1f, 0.9f));
            live.push_back(h);
        }
        CHECK(p.api->instance_destroy(p.ctx, live[3]) == AGES_OK);  // a hole in the pool
        live.erase(live.begin() + 3);
    }
    test::Bytes save(const test::Plugin& q) const
    {
        test::Bytes out;
        const ages_writer w = {&out, test::write_bytes};
        CHECK(q.desc->state_save(q.ctx, &w) == AGES_OK);
        return out;
    }
};

void roundtrip(bool rigs_first)
{
    World w;
    const test::Bytes saved = w.save(w.p);
    CHECK(w.p.desc->state_load(w.p.ctx, saved.data(), saved.size()) == AGES_ERR_STATE);

    test::Plugin q;
    if (rigs_first) {
        CHECK(q.add(1, w.blob_a) == AGES_OK);
        CHECK(q.add(2, w.blob_b) == AGES_OK);
    }
    CHECK(q.desc->state_load(q.ctx, saved.data(), saved.size() - 1) < 0);
    CHECK(q.desc->state_load(q.ctx, saved.data(), saved.size()) == AGES_OK);
    CHECK(w.save(q) == saved);  // also holds before the rigs arrive
    if (!rigs_first) {
        float v[4];
        uint32_t n = 0;
        CHECK(q.api->instance_get_values(q.ctx, w.live[0], AGES_FACERIG_STAGE_RAW, v, 4, &n) == AGES_ERR_NOT_FOUND);
        CHECK(q.add(1, w.blob_a) == AGES_OK);
        CHECK(q.add(2, w.blob_b) == AGES_OK);
    }
    CHECK(w.save(q) == saved);

    for (size_t i = 0; i < w.live.size(); ++i) {
        const ages_asset_id rig = (i < 3 ? i : i + 1) % 2 ? 2 : 1;
        test::Output x(w.p.info(rig)), y(q.info(rig));
        x.evaluate(w.p, w.live[i]);
        y.evaluate(q, w.live[i]);
        CHECK(x.result == AGES_OK && y.result == AGES_OK);
        CHECK(x.same(y));
    }
    CHECK(w.p.create(1).id == q.create(1).id);
}

void before() { roundtrip(true); }
void after() { roundtrip(false); }

void damaged()
{
    World w;
    const test::Bytes saved = w.save(w.p);
    test::Plugin q;
    test::g_quiet = true;
    test::Random rng(17);
    for (int i = 0; i < 4000; ++i) {
        test::Bytes bad = saved;
        if (i % 2) bad.resize(rng.below(uint32_t(bad.size())));
        else bad[rng.below(uint32_t(bad.size()))] ^= uint8_t(1u << rng.below(8));
        if (q.desc->state_load(q.ctx, bad.data(), bad.size()) == AGES_OK) {
            // A flip in a stored value can still load; drop everything again.
            q.desc->shutdown(q.ctx);
            CHECK(q.desc->init(&q.host, &q.ctx) == AGES_OK);
        }
    }
    CHECK(q.desc->state_load(q.ctx, saved.data(), saved.size()) == AGES_OK);
    test::g_quiet = false;
}

}  // namespace

int main()
{
    test::section("state roundtrip, rigs registered first", before);
    test::section("state roundtrip, rigs registered after", after);
    test::section("damaged state", damaged);
    CHECK(test::g_live == 0);
    return test::done();
}
