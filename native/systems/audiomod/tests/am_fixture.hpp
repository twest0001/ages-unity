// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin loaded into a counting test host, and a bank builder.
#ifndef AGES_AM_TESTS_FIXTURE_HPP
#define AGES_AM_TESTS_FIXTURE_HPP

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <vector>

#include "ages/ages_audiomod.h"
#include "ages/ages_plugin.h"
#include "tests/test_support.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

#define CHECK_NEAR(a, b, eps) CHECK(fabs(double(a) - double(b)) <= double(eps))

struct Bank {
    std::vector<ages_am_parameter> parameters;
    std::vector<ages_am_bus> buses;
    std::vector<uint32_t> bus_generators;
    std::vector<ages_am_generator> generators;
    std::vector<ages_am_patch> patches;
    std::vector<ages_am_patch_input> patch_inputs;
    std::vector<ages_am_mix> mixes;
    std::vector<ages_am_stage> stages;
    std::vector<ages_am_curve_key> curve_keys;
    std::vector<ages_am_layer> layers;
    std::vector<ages_am_palette_entry> palette_entries;
    std::vector<ages_am_palette> palettes;

    uint32_t parameter(int32_t kind, float def, float lo = 0.0f, float hi = 1.0f)
    {
        const uint32_t i = uint32_t(parameters.size());
        parameters.push_back({1000 + i, kind, AGES_AM_PARAM_FLAG_CLAMP, def, lo, hi});
        return i;
    }
    /* Bus ids are 1, 2, ... */
    uint32_t bus(uint32_t param, float def)
    {
        const uint32_t i = uint32_t(buses.size());
        buses.push_back({1 + i, param, def, 0u, uint32_t(bus_generators.size()), 0u});
        return i;
    }
    /* Attach to the bus added last. */
    void generator(const ages_am_generator& g)
    {
        bus_generators.push_back(uint32_t(generators.size()));
        generators.push_back(g);
        ++buses.back().generator_count;
    }
    void mix(uint32_t id, std::initializer_list<ages_am_stage> list, double duration = -1.0)
    {
        mixes.push_back({id, 0u, uint32_t(stages.size()), uint32_t(list.size()), duration});
        stages.insert(stages.end(), list.begin(), list.end());
    }
    ages_am_bank_desc desc() const
    {
        ages_am_bank_desc d = {};
        d.size = sizeof d;
        d.version = 1;
#define AM_ARRAY(field, count) d.field = field.data(), d.count = uint32_t(field.size())
        AM_ARRAY(parameters, parameter_count);
        AM_ARRAY(buses, bus_count);
        AM_ARRAY(bus_generators, bus_generator_count);
        AM_ARRAY(generators, generator_count);
        AM_ARRAY(patches, patch_count);
        AM_ARRAY(patch_inputs, patch_input_count);
        AM_ARRAY(mixes, mix_count);
        AM_ARRAY(stages, stage_count);
        AM_ARRAY(curve_keys, curve_key_count);
        AM_ARRAY(layers, layer_count);
        AM_ARRAY(palette_entries, palette_entry_count);
        AM_ARRAY(palettes, palette_count);
#undef AM_ARRAY
        return d;
    }
};

struct Plugin {
    TestHost host;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    const ages_am_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    Plugin()
    {
        host.space.up = {0, 1, 0};
        host.space.forward = {0, 0, 1};
        host.space.right = {1, 0, 0};
        host.space.handedness = AGES_HANDED_LEFT;
        host.space.meters_per_unit = 1.0f;
        CHECK(desc && desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_am_api*>(desc->api);
    }
    ~Plugin()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
    Plugin(const Plugin&) = delete;

    void bank(uint32_t id, const Bank& b)
    {
        const ages_am_bank_desc d = b.desc();
        CHECK(api->bank_register(ctx, id, &d) == AGES_OK);
    }
    ages_am_world world(uint32_t bank_id, uint32_t seed = 1)
    {
        const ages_am_world_desc d = {sizeof(ages_am_world_desc), 1u, bank_id, seed};
        ages_am_world w = {};
        CHECK(api->world_create(ctx, &d, &w) == AGES_OK);
        return w;
    }
    void update(ages_am_world w, double dt) { CHECK(api->world_update(ctx, w, dt) == AGES_OK); }
    ages_am_value read(ages_am_world w, uint32_t kind, uint32_t id)
    {
        const ages_am_value_ref ref = {kind, id};
        ages_am_value v = {};
        CHECK(api->values_read(ctx, w, &ref, 1, &v) == AGES_OK);
        CHECK(v.flags & AGES_AM_VALUE_FLAG_VALID);
        return v;
    }
    float bus(ages_am_world w, uint32_t id) { return read(w, AGES_AM_VALUE_BUS, id).normalized; }
    float patch(ages_am_world w, uint32_t id) { return read(w, AGES_AM_VALUE_PATCH, id).normalized; }

    std::vector<uint8_t> save()
    {
        std::vector<uint8_t> blob;
        const ages_writer writer = {&blob, [](void* user, const void* data, uint64_t size) -> ages_result {
                                        auto* out = static_cast<std::vector<uint8_t>*>(user);
                                        const uint8_t* p = static_cast<const uint8_t*>(data);
                                        out->insert(out->end(), p, p + size);
                                        return AGES_OK;
                                    }};
        CHECK(desc->state_save(ctx, &writer) == AGES_OK);
        return blob;
    }
};

#endif
