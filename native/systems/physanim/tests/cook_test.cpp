// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The cooker and asset_register: round trip, rejection of bad ragdolls, and a
// fuzz smoke over truncated and damaged blobs (run it in the sanitizer build).
#include <string.h>

#include "physanim_rig.hpp"

using namespace rig;

namespace {

struct Plugin {
    test::Host host;
    const ages_plugin_desc* desc = nullptr;
    const ages_physanim_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    Plugin() : host(test::space_unity())
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_physanim_api*>(desc->api);
        CHECK_OK(desc->init(host.get(), &ctx));
    }
    ~Plugin()
    {
        desc->shutdown(ctx);
        CHECK(host.live.load() == 0);
    }
    void rejects(const ages_physanim_ragdoll_desc& d)
    {
        test::Blob blob;
        CHECK(api->ragdoll_cook(ctx, &d, &blob.writer) == AGES_ERR_INVALID_ARG);
        CHECK(blob.size == 0);
    }
};

Chain make_chain()
{
    Chain chain(test::space_unity(), 4, 2.0f);
    chain.add_joints();
    for (int32_t i = 1; i < 4; ++i) chain.add_control(i - 1, i, 2.0f, 4.0f);
    return chain;
}

void bad_ragdolls(Plugin& p)
{
    Chain c = make_chain();
    c.parents[1] = 1;  // its own parent
    p.rejects(c.desc());
    c = make_chain();
    c.bodies[3].bone = 9;
    p.rejects(c.desc());
    c = make_chain();
    c.bodies[2].shape_count = 0;
    p.rejects(c.desc());
    c = make_chain();
    c.joints[0].parent_body = 3;  // not an ancestor
    p.rejects(c.desc());
    c = make_chain();
    c.controls[1].name_id = c.controls[0].name_id;
    p.rejects(c.desc());
    c = make_chain();
    c.shapes[0].radius = -1.0f;
    p.rejects(c.desc());
    c = make_chain();
    c.controls[0].data.angular_strength = NAN;
    p.rejects(c.desc());
    c = make_chain();
    ages_physanim_ragdoll_desc d = c.desc();
    const uint32_t pair[2] = {0, 7};
    d.disabled_pair_count = 1;
    d.disabled_pairs = pair;
    p.rejects(d);
}

// FNV-1a over the payload, so that a damaged blob reaches the field checks.
void rehash(uint8_t* blob, size_t size)
{
    uint64_t h = 14695981039346656037ull;
    for (size_t i = sizeof(ages_asset_header); i < size; ++i) h = (h ^ blob[i]) * 1099511628211ull;
    ages_asset_header header;
    memcpy(&header, blob, sizeof(header));
    header.content_hash = h;
    memcpy(blob, &header, sizeof(header));
}

void blobs(Plugin& p)
{
    const Chain chain = make_chain();
    const ages_physanim_ragdoll_desc d = chain.desc();
    test::Blob first, second;
    CHECK_OK(p.api->ragdoll_cook(p.ctx, &d, &first.writer));
    CHECK_OK(p.api->ragdoll_cook(p.ctx, &d, &second.writer));
    CHECK(first.size == second.size && memcmp(first.data, second.data, first.size) == 0);

    CHECK_OK(p.api->asset_register(p.ctx, 7, first.data, first.size, 0));
    CHECK(p.api->asset_register(p.ctx, 7, first.data, first.size, 0) == AGES_ERR_STATE);
    ages_physanim_ragdoll_info info = {};
    info.size = sizeof(info);
    info.version = AGES_PHYSANIM_RAGDOLL_INFO_VERSION;
    CHECK_OK(p.api->ragdoll_info(p.ctx, 7, &info));
    CHECK(info.body_count == 4);
    CHECK_OK(p.api->asset_unregister(p.ctx, 7));
    CHECK(p.api->asset_unregister(p.ctx, 7) == AGES_ERR_NOT_FOUND);

    // Exact-size heap copies, so that the sanitizer sees any read past the end.
    for (size_t size = 1; size < first.size; size += 7) {
        uint8_t* cut = static_cast<uint8_t*>(malloc(size));
        memcpy(cut, first.data, size);
        CHECK(p.api->asset_register(p.ctx, 8, cut, size, 0) != AGES_OK);
        free(cut);
    }
    uint8_t* damaged = static_cast<uint8_t*>(malloc(first.size));
    for (size_t i = sizeof(ages_asset_header); i < first.size; i += 3) {
        memcpy(damaged, first.data, first.size);
        damaged[i] ^= 0x40;
        CHECK(p.api->asset_register(p.ctx, 8, damaged, first.size, 0) != AGES_OK);
    }
    // With a matching hash only the field checks stand: accept or refuse, never crash.
    uint32_t random = 1;
    for (int round = 0; round < 2000; ++round) {
        memcpy(damaged, first.data, first.size);
        for (int k = 0; k < 4; ++k) {
            random = random * 1664525u + 1013904223u;
            const size_t at = sizeof(ages_asset_header) + (random >> 8) % (first.size - sizeof(ages_asset_header));
            random = random * 1664525u + 1013904223u;
            damaged[at] = uint8_t(random >> 24);
        }
        rehash(damaged, first.size);
        if (p.api->asset_register(p.ctx, 9, damaged, first.size, 0) == AGES_OK)
            CHECK_OK(p.api->asset_unregister(p.ctx, 9));
    }
    free(damaged);
}

}  // namespace

int main()
{
    Plugin p;
    bad_ragdolls(p);
    blobs(p);
    printf("AGES-PASS physanim cook\n");
    return 0;
}
