// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blobs: stable bytes, load into a fresh context, missing assets and
// damaged or truncated blobs.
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
};

bool same(const test::Blob& a, const test::Blob& b)
{
    return a.size == b.size && memcmp(a.data, b.data, a.size) == 0;
}

}  // namespace

int main()
{
    Chain chain(test::space_unity(), 4, 2.0f);
    chain.add_joints();
    for (int32_t i = 1; i < 4; ++i) chain.add_control(i - 1, i, 2.0f, 4.0f);

    Plugin source;
    register_chain(source.api, source.ctx, 1, chain);
    ages_physanim_instance inst[3];
    for (int i = 0; i < 3; ++i) inst[i] = create(source.api, source.ctx, 1, AGES_PHYSANIM_SPACE_WORLD);
    CHECK_OK(source.api->instance_destroy(source.ctx, inst[1]));  // a hole in the pool
    CHECK_OK(source.api->blend(source.ctx, inst[2], 0, AGES_PHYSANIM_UPDATE_TARGET_ALL, 0.25f, 1.0f, AGES_EASE_LINEAR));

    test::Blob saved, again;
    CHECK_OK(source.desc->state_save(source.ctx, &saved.writer));
    CHECK_OK(source.desc->state_save(source.ctx, &again.writer));
    CHECK(same(saved, again));
    CHECK(source.desc->state_load(source.ctx, saved.data, saved.size) == AGES_ERR_STATE);

    Plugin target;
    CHECK(target.desc->state_load(target.ctx, saved.data, saved.size) == AGES_ERR_NOT_FOUND);
    register_chain(target.api, target.ctx, 1, chain);
    for (size_t size = 0; size < saved.size; size += 8)
        CHECK(target.desc->state_load(target.ctx, saved.data, size) != AGES_OK);
    uint8_t* damaged = static_cast<uint8_t*>(malloc(saved.size));
    for (size_t i = 64; i < saved.size; i += 5) {
        memcpy(damaged, saved.data, saved.size);
        damaged[i] ^= 0x10;
        CHECK(target.desc->state_load(target.ctx, damaged, saved.size) != AGES_OK);
    }
    free(damaged);

    CHECK_OK(target.desc->state_load(target.ctx, saved.data, saved.size));
    test::Blob restored;
    CHECK_OK(target.desc->state_save(target.ctx, &restored.writer));
    CHECK(same(saved, restored));
    CHECK_OK(target.api->instance_destroy(target.ctx, inst[0]));  // ids survive
    CHECK(target.api->instance_destroy(target.ctx, inst[1]) == AGES_ERR_INVALID_HANDLE);

    printf("AGES-PASS physanim state\n");
    return 0;
}
