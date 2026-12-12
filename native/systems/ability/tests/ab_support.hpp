// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Test support for ages_ability: asset builders for our own layouts and a thin
// wrapper over the plugin API.
#pragma once

#include <string>
#include <vector>

#include "ages/ages_ability.h"
#include "ages/ages_ability_calc.h"
#include "ages/ages_tags.h"
#include "ages/tags_iface.hpp"
#include "systems/sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace abt {

using test::Bytes;

inline uint32_t id(const char* name) { return ages_name_id(name); }
inline uint32_t tag_id(const char* name) { return ages_tag_id(name); }  // tags ignore case

// An asset: its fixed struct (header included) followed by the arrays it spans.
struct Tail {
    explicit Tail(size_t fixed) : base(fixed) {}
    size_t base;
    Bytes bytes;
    ages_ab_span raw(const void* data, size_t size, uint32_t count)
    {
        while ((base + bytes.size()) % 8) bytes.push_back(0);
        const ages_ab_span s = {uint32_t(base + bytes.size()), count};
        const uint8_t* p = static_cast<const uint8_t*>(data);
        bytes.insert(bytes.end(), p, p + size);
        return s;
    }
    template <class T>
    ages_ab_span add(const std::vector<T>& v)
    {
        return raw(v.data(), v.size() * sizeof(T), uint32_t(v.size()));
    }
    template <class Def>
    Bytes finish(Def& def, int32_t kind, uint32_t version, uint64_t asset)
    {
        def.header = {AGES_AB_ASSET_MAGIC, kind, version, 0, asset, sizeof(Def) + bytes.size()};
        Bytes out(sizeof(Def) + bytes.size());
        memcpy(out.data(), &def, sizeof(Def));
        if (!bytes.empty()) memcpy(out.data() + sizeof(Def), bytes.data(), bytes.size());
        return out;
    }
};

inline ages_ab_attr_def attr(const char* name, float value, uint32_t flags = 0)
{
    ages_ab_attr_def a = {};
    a.id = id(name);
    a.flags = flags;
    a.default_value.value = value;
    return a;
}
inline ages_ab_attr_def bounded(const char* name, float value, float min, const char* max_attribute)
{
    ages_ab_attr_def a = attr(name, value);
    a.min_kind = AGES_AB_BOUND_CONST;
    a.min_value = min;
    a.max_kind = AGES_AB_BOUND_ATTRIBUTE;
    a.max_attribute = id(max_attribute);
    return a;
}
inline ages_ab_meta_rule meta_rule(const char* meta, const char* target, float scale)
{
    ages_ab_meta_rule r = {};
    r.meta_attribute = id(meta);
    r.target_attribute = id(target);
    r.scale = scale;
    return r;
}
inline Bytes schema(uint64_t asset, const std::vector<ages_ab_attr_def>& attrs,
                    const std::vector<ages_ab_meta_rule>& rules = {})
{
    ages_ab_schema s = {};
    Tail t(sizeof s);
    s.attributes = t.add(attrs);
    s.meta_rules = t.add(rules);
    return t.finish(s, AGES_AB_ASSET_SCHEMA, AGES_AB_SCHEMA_VERSION, asset);
}

// A header followed by a blob built by the tag library.
inline Bytes wrapped(uint64_t asset, int32_t kind, const Bytes& body)
{
    struct {
        ages_ab_asset_header header;
    } h = {};
    Tail t(sizeof h);
    t.bytes = body;
    return t.finish(h, kind, 1, asset);
}
inline Bytes tag_dictionary(const std::vector<std::string>& names)
{
    std::vector<ages_tag_source> sources;
    for (const std::string& n : names) sources.push_back(ages_tag_source{n.c_str(), 0, 0});
    Bytes out;
    const ages_writer w = {&out, test::write_bytes};
    ages::tags::Log log = {ages::Host(test::host()), "test"};
    CHECK(ages::tags::dictionary_build(sources.data(), uint32_t(sources.size()), 0, &w, log) == AGES_OK);
    return out;
}
inline Bytes cue_routes(uint64_t asset, const Bytes& dictionary, const char* root, const std::vector<uint32_t>& handlers)
{
    ages::tags::Dictionary d;
    CHECK(d.load(dictionary.data(), dictionary.size()) == AGES_OK);
    Bytes out;
    const ages_writer w = {&out, test::write_bytes};
    CHECK(ages::tags::cue_routes_build(d, tag_id(root), handlers.data(), uint32_t(handlers.size()),
                                       ages::Host(test::host()), &w)
          == AGES_OK);
    return wrapped(asset, AGES_AB_ASSET_CUE_ROUTES, out);
}

inline Bytes curves(uint64_t asset, uint32_t row, const std::vector<ages_ab_curve_key>& keys)
{
    ages_ab_curve_table c = {};
    Tail t(sizeof c);
    c.rows = t.add(std::vector<ages_ab_curve_row>{{row, 0, uint32_t(keys.size()), 0}});
    c.keys = t.add(keys);
    return t.finish(c, AGES_AB_ASSET_CURVES, AGES_AB_CURVES_VERSION, asset);
}

inline ages_ab_calc_instr op(uint8_t code, uint32_t imm = 0, uint8_t a = 0, uint16_t b = 0)
{
    return ages_ab_calc_instr{code, a, b, imm};
}
inline ages_ab_calc_instr push(float v)
{
    uint32_t bits;
    memcpy(&bits, &v, 4);
    return op(AGES_AB_OP_PUSH, bits);
}
inline Bytes calc(uint64_t asset, int32_t purpose, const std::vector<ages_ab_calc_capture>& captures,
                  const std::vector<ages_ab_calc_instr>& code, uint32_t flags = 0)
{
    ages_ab_calc_program p = {};
    p.purpose = purpose;
    p.flags = flags;
    Tail t(sizeof p);
    p.captures = t.add(captures);
    p.code = t.add(code);
    return t.finish(p, AGES_AB_ASSET_CALC, AGES_AB_CALC_VERSION, asset);
}

/* ---- the plugin ------------------------------------------------------------ */
struct Plugin {
    const ages_plugin_desc* desc = nullptr;
    const ages_ability_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_ab_world world = {0};
    std::vector<ages_ab_event> seen;  // events drained so far

    Plugin()
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        api = static_cast<const ages_ability_api*>(desc->api);
        CHECK(desc->init(test::host(), &ctx) == AGES_OK);
    }
    ~Plugin() { desc->shutdown(ctx); }
    Plugin(const Plugin&) = delete;

    void add(const Bytes& blob) { CHECK(api->asset_register(ctx, blob.data(), blob.size()) == AGES_OK); }
    ages_result link() { return api->assets_link(ctx, 0); }
    void create_world(uint32_t flags = AGES_AB_WORLD_EVENTS_ALL_ATTRIBUTES, uint64_t seed = 1)
    {
        ages_ab_world_desc d = {};
        d.size = sizeof d;
        d.version = AGES_AB_WORLD_DESC_VERSION;
        d.flags = flags;
        d.seed = seed;
        CHECK(api->world_create(ctx, &d, &world) == AGES_OK);
    }
    ages_ab_actor actor(uint64_t schema_id, const std::vector<uint32_t>& tags = {})
    {
        ages_ab_actor_desc d = {};
        d.schema = schema_id;
        d.level = 1.0f;
        for (uint32_t t : tags) d.initial_tags.ids[d.initial_tags.count++] = t;
        ages_ab_actor out = {0};
        CHECK(api->actors_create(ctx, world, &d, 1, &out) == AGES_OK);
        return out;
    }
    ages_ab_effect_spec spec(uint64_t def, ages_ab_actor source, ages_ab_actor target)
    {
        ages_ab_effect_spec s = {};
        s.def = def;
        s.source = source;
        s.target = target;
        s.level = 1.0f;
        return s;
    }
    ages_ab_apply_result apply(const ages_ab_effect_spec& s)
    {
        ages_ab_apply_result r = {};
        CHECK(api->effects_apply(ctx, world, &s, 1, &r) == AGES_OK);
        drain();
        return r;
    }
    ages_ab_apply_result apply(uint64_t def, ages_ab_actor source, ages_ab_actor target)
    {
        return apply(spec(def, source, target));
    }
    void remove(ages_ab_effect e, int32_t stacks = -1)
    {
        const ages_ab_effect_remove r = {e, stacks, 0};
        CHECK(api->effects_remove(ctx, world, &r, 1) == AGES_OK);
        drain();
    }
    float value(ages_ab_actor a, const char* attribute, float* base = nullptr)
    {
        const ages_ab_attr_ref ref = {a, id(attribute), 0};
        float current = 0.0f;
        CHECK(api->attributes_read(ctx, world, &ref, 1, &current, base) == AGES_OK);
        return current;
    }
    int32_t tag_count(ages_ab_actor a, const char* tag)
    {
        int32_t n = -1;
        CHECK(api->tags_count(ctx, world, a, tag_id(tag), &n) == AGES_OK);
        return n;
    }
    void loose(ages_ab_actor a, const char* tag, int32_t delta)
    {
        const ages_ab_tag_delta d = {a, tag_id(tag), delta};
        CHECK(api->tags_add_loose(ctx, world, &d, 1) == AGES_OK);
        drain();
    }
    void step(float dt)
    {
        CHECK(api->frame_step(ctx, world, dt) == AGES_OK);
        drain();
    }
    // Advance in 0.1 s frames, as the original tests tick their world.
    void tick(float seconds)
    {
        while (seconds > 0.0f) {
            const float d = seconds < 0.1f ? seconds : 0.1f;
            step(d);
            seconds -= d;
        }
    }
    void drain()
    {
        const ages_ab_event* e = nullptr;
        uint64_t n = 0;
        CHECK(api->events_get(ctx, world, &e, &n) == AGES_OK);
        seen.insert(seen.end(), e, e + n);
        CHECK(api->events_consume(ctx, world, n) == AGES_OK);
    }
    int count(int32_t kind, uint64_t asset = 0, int32_t i0 = -1000) const
    {
        int n = 0;
        for (const ages_ab_event& e : seen)
            if (e.kind == kind && (!asset || e.asset == asset) && (i0 == -1000 || e.i0 == i0)) ++n;
        return n;
    }
};

inline bool near(float a, float b, float tolerance = 1e-4f) { return a - b <= tolerance && b - a <= tolerance; }

}  // namespace abt
