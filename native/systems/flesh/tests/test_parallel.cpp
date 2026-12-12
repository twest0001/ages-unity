// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Colour batches handed to parallel_for give the same bytes as a serial step,
// whatever order the ranges run in.
#include "flesh_fixture.hpp"

static void AGES_CALL backwards(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
{
    ++*static_cast<int*>(user);
    const uint32_t step = grain ? grain : 1u;
    for (uint32_t end = count; end > 0;) {
        const uint32_t begin = end > step ? end - step : 0u;
        fn(fn_user, begin, end, 0u);
        end = begin;
    }
}

static std::vector<ages_vec3> run(test::Host& host)
{
    test::World w(host);
    test::Box box;
    // Fine enough that colours exceed the fan-out grain of 40 tets.
    CHECK(box.build(host.core(), 0.2f, 0.4f, 0.2f, 0.025f));
    const ages_writer out = test::writer(w.blob);
    CHECK(w.api->asset_cook(w.ctx, &box.desc, &out) == AGES_OK);
    CHECK(w.register_asset() && w.create());
    for (int i = 0; i < 30; ++i) {
        w.bone.pos.x += 0.005f;
        CHECK(w.step() == AGES_OK);
    }
    return w.positions();
}

int main()
{
    test::section("fanned out and serial steps agree bit for bit", [] {
        test::Host serial, fanned;
        int calls = 0;
        fanned.api.user = &calls;
        fanned.api.parallel_for = backwards;
        fanned.api.flags |= AGES_HOST_FLAG_FRAME_PARALLEL;
        const std::vector<ages_vec3> a = run(serial), b = run(fanned);
        CHECK(calls > 0);
        CHECK(a.size() == b.size() && memcmp(a.data(), b.data(), a.size() * sizeof(ages_vec3)) == 0);
    });
    return test::done();
}
