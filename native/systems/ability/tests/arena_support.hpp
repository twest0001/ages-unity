// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The effects_arena scenario driven from C++ tests.
#pragma once

#include <memory>

#include "ages/core/rng.hpp"
#include "systems/ability/cli/arena.h"
#include "systems/ability/tests/ab_support.hpp"

namespace abt {

inline Bytes arena_dictionary()
{
    uint32_t n = 0;
    const char* const* names = ages_ab_arena_tags(&n);
    return tag_dictionary(std::vector<std::string>(names, names + n));
}

struct Arena : Plugin {
    std::unique_ptr<ages_ab_arena> host{new ages_ab_arena()};
    uint64_t trace = 14695981039346656037ull;
    int kinds[32] = {};  // events seen per kind

    Arena()
    {
        const Bytes dictionary = arena_dictionary();
        CHECK(ages_ab_arena_register(api, ctx, dictionary.data(), dictionary.size()) == AGES_OK);
    }
    void setup(uint32_t actors)
    {
        CHECK(ages_ab_arena_setup(host.get(), api, ctx, actors) == AGES_OK);
        world = host->world;
        drain_arena();
    }
    static void fold(void* user, const void* data, uint64_t size)
    {
        Arena& a = *static_cast<Arena*>(user);
        const uint8_t* p = static_cast<const uint8_t*>(data);
        for (uint64_t i = 0; i < size; ++i) a.trace = (a.trace ^ p[i]) * 1099511628211ull;
    }
    void script() { CHECK(ages_ab_arena_script(host.get(), api, ctx, fold, this) == AGES_OK); }
    void drain_arena()
    {
        const ages_ab_event* e = nullptr;
        uint64_t n = 0;
        CHECK(api->events_get(ctx, world, &e, &n) == AGES_OK);
        for (uint64_t i = 0; i < n; ++i)
            if (e[i].kind >= 0 && e[i].kind < 32) ++kinds[e[i].kind];
        CHECK(ages_ab_arena_events(host.get(), api, ctx, fold, this) == AGES_OK);
    }
    void frame()
    {
        script();
        CHECK(api->frame_step(ctx, world, ARENA_DT) == AGES_OK);
        drain_arena();
    }
    Bytes save() { return test::save_state(desc, ctx); }
};

}  // namespace abt
