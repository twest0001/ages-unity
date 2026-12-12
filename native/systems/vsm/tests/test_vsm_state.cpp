// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blobs: byte-identical round trips and a loaded copy that carries on
// exactly like the original.
#include "tests/vsm_script.hpp"

using namespace test;

namespace {

void round_trip()
{
    Vsm empty, empty_copy;
    const Bytes blank = empty.save();
    CHECK_OK(empty_copy.desc->state_load(empty_copy.ctx, blank.data(), blank.size()));
    CHECK(empty_copy.save() == blank);

    Vsm a;
    Script script;
    script.setup(a);
    // Queued work that no frame has processed yet.
    const Bytes queued = a.save();
    Vsm b;
    CHECK_OK(b.desc->state_load(b.ctx, queued.data(), queued.size()));
    CHECK(b.save() == queued);

    for (int i = 0; i < 25; ++i) script.step(a);
    script.mutate(a, a.frame_number + 1);
    const Bytes saved = a.save();
    Vsm c;
    CHECK_OK(c.desc->state_load(c.ctx, saved.data(), saved.size()));
    CHECK(c.save() == saved);
    CHECK(c.desc->state_load(c.ctx, saved.data(), saved.size()) == AGES_ERR_STATE);
}

void carries_on()
{
    Vsm a;
    Script script;
    script.setup(a);
    for (int i = 0; i < 31; ++i) script.step(a);
    const Bytes saved = a.save();

    Vsm b;
    b.frame_number = a.frame_number;
    CHECK_OK(b.desc->state_load(b.ctx, saved.data(), saved.size()));
    ages_vsm_resource_desc ra, rb;
    CHECK_OK(a.api->get_resource_desc(a.ctx, &ra));
    CHECK_OK(b.api->get_resource_desc(b.ctx, &rb));
    CHECK(memcmp(&ra, &rb, sizeof ra) == 0);

    Script copy = script;  // the host's handles stay valid
    for (int i = 0; i < 40; ++i) {
        const FrameOut x = script.step(a);
        const FrameOut y = copy.step(b);
        CHECK(flatten(x) == flatten(y));
        if (i == 0) {
            // Every cached page maps one to one: nothing is dropped by the swap.
            CHECK((y.info.flags & AGES_VSM_INFO_PREV_GPU_DATA) && !(y.info.flags & AGES_VSM_INFO_RESOURCES_CHANGED));
            size_t kept = 0;
            for (const ages_vsm_next_data& n : y.next) kept += (n.flags & AGES_VSM_NEXT_KEEP_PAGE) != 0;
            CHECK(kept > 20);
        }
    }
    CHECK(a.save() == b.save());
}

void saved_mid_frame()
{
    Vsm a;
    Script script;
    script.setup(a);
    for (int i = 0; i < 5; ++i) script.step(a);
    const std::vector<ages_vsm_view_light> pairs = script.pairs(1);
    const ages_vsm_frame_desc desc = { sizeof desc, AGES_VSM_FRAME_DESC_VERSION, ++a.frame_number, 0, pairs.data(),
                                       uint32_t(pairs.size()), 0 };
    ages_vsm_frame_info info;
    CHECK_OK(a.api->begin_frame(a.ctx, &desc, &info));
    const Bytes saved = a.save();
    Vsm b;
    b.frame_number = a.frame_number;
    CHECK_OK(b.desc->state_load(b.ctx, saved.data(), saved.size()));
    // The unfinished frame may have changed the GPU pages: drop them.
    const FrameOut o = b.frame(pairs);
    CHECK(!(o.info.flags & AGES_VSM_INFO_PREV_GPU_DATA));
}

void rejects_other_blobs()
{
    Vsm a;
    Script script;
    script.setup(a);
    script.step(a);
    Bytes blob = a.save();
    Vsm b;
    Bytes bad = blob;
    bad[0] ^= 1;
    CHECK(b.desc->state_load(b.ctx, bad.data(), bad.size()) == AGES_ERR_CORRUPT_DATA);
    bad = blob;
    bad.resize(bad.size() / 2);
    CHECK(b.desc->state_load(b.ctx, bad.data(), bad.size()) == AGES_ERR_CORRUPT_DATA);
    bad = blob;
    bad[bad.size() - 9] ^= 1;  // CRC
    CHECK(b.desc->state_load(b.ctx, bad.data(), bad.size()) == AGES_ERR_CORRUPT_DATA);
    // A failed load leaves an empty, usable context.
    CHECK(b.stats().light_count == 0 && b.stats().caster_count == 0);
    CHECK_OK(b.desc->state_load(b.ctx, blob.data(), blob.size()));
}

}  // namespace

int main()
{
    section("state: save, load, save is byte-identical", round_trip);
    section("state: a loaded copy continues with identical outputs", carries_on);
    section("state: saved during a frame drops the cache", saved_mid_frame);
    section("state: damaged blobs are refused cleanly", rejects_other_blobs);
    return finish();
}
