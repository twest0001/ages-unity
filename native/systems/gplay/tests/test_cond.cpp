// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Conditions through the function table: validation, tags, invalidation, handles
// and the state blob.
#include "gplay_test.hpp"

using namespace gptest;

namespace {

void tag_conditions()
{
    Library lib;
    lib.create_world();
    const uint32_t status = ages_tag_id("Status"), stun = ages_tag_id("Status.Stun"), other = ages_tag_id("Other");

    const ages_tag_source sources[] = {{"Status.Stun", 0, 0}, {"Other", 0, 0}};
    Bytes dictionary;
    const ages_writer writer = {&dictionary, write_fn};
    ages::tags::Log log = {ages::Host(&lib.host.api), "test"};
    CHECK(ages::tags::dictionary_build(sources, 2, AGES_TAGS_BUILD_KEEP_NAMES, &writer, log) == AGES_OK);

    CondBuilder b;
    const uint32_t t = b.slot("tags", AGES_GPLAY_VALUE_TAGS, AGES_GPLAY_COND_SLOT_PERSISTENT);
    ages_gplay_cond_def& c = b.condition(AGES_GPLAY_COND_TAG_MATCH, t);
    c.tag_count = 1;
    c.words[0] = status;
    CHECK(lib.add(1, b.build()) == AGES_OK);
    b.conditions[0].flags = AGES_GPLAY_MATCH_EXACT;
    CHECK(lib.add(2, b.build()) == AGES_OK);

    const ages_gplay_cond_state any = lib.state(1), exact = lib.state(2);
    for (const ages_gplay_cond_state s : {any, exact}) {
        CHECK(lib.write(s, t, tags({stun})) == AGES_OK);
        CHECK(lib.api->cond_activate(lib.ctx, lib.world, s) == AGES_OK);
    }
    CHECK(!lib.eval(any));  // no dictionary: parents are unknown
    CHECK(lib.api->dict_load(lib.ctx, dictionary.data(), dictionary.size()) == AGES_OK);
    CHECK(lib.eval(any));  // loading it invalidated the cached result
    CHECK(!lib.eval(exact));
    CHECK(lib.write(any, t, tags({other})) == AGES_OK);
    CHECK(!lib.eval(any));
}

void validation_and_lifetime()
{
    Library lib;
    lib.create_world();
    CondBuilder b;
    const uint32_t v = b.slot("v", AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_PERSISTENT);
    b.equals(v, 1);
    const Bytes good = b.build();

    Bytes bad = good;
    bad.pop_back();
    CHECK(lib.add(1, bad) == AGES_ERR_CORRUPT_DATA);
    b.conditions[0].slot_a = 7;
    CHECK(lib.add(1, b.build()) == AGES_ERR_CORRUPT_DATA);
    char text[256];
    uint32_t length = 0;
    CHECK(lib.api->cond_validate(lib.ctx, view_of(b.build()), text, sizeof(text), &length) == AGES_OK);
    CHECK(length > 0);
    CHECK(lib.api->cond_validate(lib.ctx, view_of(good), text, sizeof(text), &length) == AGES_OK);
    CHECK(length == 0);

    CHECK(lib.add(1, good) == AGES_OK);
    CHECK(lib.add(1, good) == AGES_OK);
    const ages_gplay_cond_state s = lib.state(1);
    CHECK(lib.api->asset_unregister(lib.ctx, 1) == AGES_ERR_STATE);
    CHECK(lib.write(s, 5, i32(0)) == AGES_ERR_INVALID_ARG);
    CHECK(lib.api->cond_state_destroy(lib.ctx, lib.world, s) == AGES_OK);
    CHECK(lib.api->cond_state_destroy(lib.ctx, lib.world, s) == AGES_ERR_INVALID_HANDLE);
    CHECK(lib.api->asset_unregister(lib.ctx, 1) == AGES_OK);
}

void state_round_trip()
{
    CondBuilder b;
    const uint32_t v = b.slot("v", AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_PERSISTENT);
    b.equals(v, 1);
    const Bytes asset = b.build();

    Bytes blob;
    ages_gplay_world world;
    ages_gplay_cond_state s;
    {
        Library old;
        old.create_world();
        CHECK(old.add(1, asset) == AGES_OK);
        s = old.state(1);
        CHECK(old.write(s, v, i32(1)) == AGES_OK);
        CHECK(old.api->cond_activate(old.ctx, old.world, s) == AGES_OK);
        CHECK(old.eval(s));
        const ages_writer writer = {&blob, write_fn};
        CHECK(old.desc->state_save(old.ctx, &writer) == AGES_OK);
        world = old.world;
    }
    Library next;
    CHECK(next.desc->state_load(next.ctx, blob.data(), blob.size()) == AGES_ERR_STATE);  // asset missing
    CHECK(next.add(1, asset) == AGES_OK);
    CHECK(next.desc->state_load(next.ctx, blob.data(), blob.size()) == AGES_OK);
    next.world = world;
    CHECK(next.eval(s));
    CHECK(next.write(s, v, i32(0)) == AGES_OK);
    CHECK(!next.eval(s));
}

// Truncations and single-byte damage must never crash.
void damaged_assets()
{
    Library lib;
    CondBuilder b;
    const uint32_t v = b.slot("v", AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_PERSISTENT);
    b.equals(v, 1);
    const Bytes good = b.build();
    for (size_t n = 0; n < good.size(); ++n)
        CHECK(lib.add(1, Bytes(good.begin(), good.begin() + long(n))) != AGES_OK);
    for (size_t i = 0; i < good.size(); ++i) {
        Bytes bad = good;
        bad[i] ^= 0xFF;
        if (lib.add(1, bad) == AGES_OK) CHECK(lib.api->asset_unregister(lib.ctx, 1) == AGES_OK);
    }
}

}  // namespace

int main()
{
    tag_conditions();
    validation_and_lifetime();
    state_round_trip();
    printf("AGES-PASS GP-A-4 persistent writes, tags, handles and state\n");
    damaged_assets();
    printf("AGES-PASS GP-A-7 damaged condition assets\n");
    return 0;
}
