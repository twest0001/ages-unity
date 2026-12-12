// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Builds the action and context blobs of ages_input.h for tests.
#pragma once

#include <stdint.h>
#include <string.h>

#include <vector>

#include "ages/ages_input.h"

namespace input_test {

typedef std::vector<uint8_t> Blob;

template <class T>
void put(Blob& b, const T& v)
{
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    b.insert(b.end(), p, p + sizeof(T));
}

inline ages_input_modifier_def modifier(int32_t type, float x = 0.f, float y = 0.f, float z = 0.f)
{
    ages_input_modifier_def m = {};
    m.type = type;
    m.p[0] = x;
    m.p[1] = y;
    m.p[2] = z;
    return m;
}

inline ages_input_trigger_def trigger(int32_t type, float p0 = 0.f, uint32_t flags = 0, int32_t i0 = 0,
                                      uint32_t action_id = 0)
{
    ages_input_trigger_def t = {};
    t.type = type;
    t.flags = flags;
    t.actuation = AGES_INPUT_DEFAULT_ACTUATION;
    t.p0 = p0;
    t.i0 = i0;
    t.action_id = action_id;
    return t;
}

struct Action {
    int32_t value_type = AGES_INPUT_VALUE_BOOL;
    int32_t accumulation = AGES_INPUT_ACCUMULATE_HIGHEST;
    uint32_t flags = AGES_INPUT_ACTION_CONSUME_INPUT;
    std::vector<ages_input_modifier_def> modifiers;
    std::vector<ages_input_trigger_def> triggers;

    Blob blob() const
    {
        ages_input_action_header h = {};
        h.magic = AGES_INPUT_ACTION_MAGIC;
        h.version = AGES_INPUT_ASSET_VERSION;
        h.total_size = uint32_t(sizeof(h) + modifiers.size() * sizeof(ages_input_modifier_def) +
                                triggers.size() * sizeof(ages_input_trigger_def));
        h.value_type = value_type;
        h.accumulation = accumulation;
        h.flags = flags;
        h.modifier_count = uint32_t(modifiers.size());
        h.trigger_count = uint32_t(triggers.size());
        Blob b;
        put(b, h);
        for (const auto& m : modifiers) put(b, m);
        for (const auto& t : triggers) put(b, t);
        return b;
    }
};

struct Mapping {
    uint32_t action_id;
    uint32_t key_id;
    std::vector<ages_input_modifier_def> modifiers;
    std::vector<ages_input_trigger_def> triggers;
    uint32_t name_id = AGES_INPUT_NONE;
};

struct Context {
    uint32_t flags = 0;
    std::vector<Mapping> mappings;

    Blob blob() const
    {
        std::vector<ages_input_mapping_def> defs;
        std::vector<ages_input_modifier_def> mods;
        std::vector<ages_input_trigger_def> trigs;
        for (const Mapping& m : mappings) {
            ages_input_mapping_def d = {};
            d.action_id = m.action_id;
            d.key_id = m.key_id;
            d.name_id = m.name_id;
            d.first_modifier = uint32_t(mods.size());
            d.modifier_count = uint32_t(m.modifiers.size());
            d.first_trigger = uint32_t(trigs.size());
            d.trigger_count = uint32_t(m.triggers.size());
            mods.insert(mods.end(), m.modifiers.begin(), m.modifiers.end());
            trigs.insert(trigs.end(), m.triggers.begin(), m.triggers.end());
            defs.push_back(d);
        }
        ages_input_context_header h = {};
        h.magic = AGES_INPUT_CONTEXT_MAGIC;
        h.version = AGES_INPUT_ASSET_VERSION;
        h.flags = flags;
        h.profile_count = 1;
        h.mapping_count = uint32_t(defs.size());
        h.modifier_count = uint32_t(mods.size());
        h.trigger_count = uint32_t(trigs.size());
        h.total_size = uint32_t(sizeof(h) + sizeof(ages_input_profile_def) + defs.size() * sizeof(defs[0]) +
                                mods.size() * sizeof(ages_input_modifier_def) +
                                trigs.size() * sizeof(ages_input_trigger_def));
        const ages_input_profile_def profile = {0, 0, h.mapping_count, 0};
        Blob b;
        put(b, h);
        put(b, profile);
        for (const auto& d : defs) put(b, d);
        for (const auto& m : mods) put(b, m);
        for (const auto& t : trigs) put(b, t);
        return b;
    }
};

}  // namespace input_test
