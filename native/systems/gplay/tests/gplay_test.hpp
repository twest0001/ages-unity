// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the gplay tests: the plugin, a counting host and asset builders.
#ifndef AGES_GPLAY_TEST_HPP
#define AGES_GPLAY_TEST_HPP

#include <string.h>

#include <vector>

#include "../../../tests/test_support.hpp"
#include "ages/epic/ages_gplay_defs.h"
#include "ages/tags_iface.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace gptest {

typedef std::vector<uint8_t> Bytes;

inline void AGES_CALL log_fn(void*, int32_t level, const char* system, const char* message)
{
    if (level >= AGES_LOG_WARN) fprintf(stderr, "[%s] %s\n", system, message);
}

template <class T>
void append(Bytes& b, const T& v)
{
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    b.insert(b.end(), p, p + sizeof(T));
}

inline ages_result AGES_CALL write_fn(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
}

inline ages_cview view_of(const Bytes& b) { return ages_cview{b.data(), b.size(), 1, 0}; }

struct Library {
    TestHost host;
    const ages_plugin_desc* desc;
    const ages_gplay_api* api;
    ages_plugin_ctx* ctx = nullptr;
    ages_gplay_world world = {0};

    Library()
    {
        host.api.log = log_fn;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        api = static_cast<const ages_gplay_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Library()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
    void create_world()
    {
        const ages_gplay_world_desc d = {sizeof(d), AGES_GPLAY_WORLD_DESC_VERSION, 0, 0, 0, 0};
        CHECK(api->world_create(ctx, &d, &world) == AGES_OK);
    }
    ages_result add(uint64_t id, const Bytes& blob) { return api->asset_register(ctx, id, view_of(blob)); }
    ages_gplay_cond_state state(uint64_t asset)
    {
        ages_gplay_cond_state s = {0};
        CHECK(api->cond_state_create(ctx, world, asset, 0, &s) == AGES_OK);
        return s;
    }
    ages_result write(ages_gplay_cond_state s, uint32_t slot, const ages_gplay_value& value)
    {
        const ages_gplay_cond_write w = {s, slot, 0, value};
        return api->cond_write(ctx, world, &w, 1);
    }
    bool eval(ages_gplay_cond_state s, const ages_gplay_value* values = nullptr, uint32_t stride = 0)
    {
        int32_t result = -1;
        const ages_cview states = {&s, 1, sizeof(s), 0};
        const ages_cview v = {values, stride, sizeof(ages_gplay_value), 0};
        const ages_view out = {&result, 1, sizeof(result), 0};
        CHECK(api->cond_eval_range(ctx, world, &states, &v, stride, 0, 1, &out) == AGES_OK);
        return result != 0;
    }
};

inline ages_gplay_value i32(int32_t x)
{
    ages_gplay_value v = {};
    v.type = AGES_GPLAY_VALUE_I32;
    memcpy(v.words, &x, 4);
    return v;
}

inline ages_gplay_value tags(const std::vector<uint32_t>& ids)
{
    ages_gplay_value v = {};
    v.type = AGES_GPLAY_VALUE_TAGS;
    v.count = uint32_t(ids.size());
    for (size_t i = 0; i < ids.size() && i < 8; ++i) v.words[i] = ids[i];
    return v;
}

// An AGCQ blob: slots with names, conditions, and the byte pool they point into.
struct CondBuilder {
    std::vector<ages_gplay_cond_slot_def> slots;
    std::vector<ages_gplay_cond_def> conditions;
    Bytes pool;

    uint32_t slot(const char* name, uint32_t type, uint32_t data_type)
    {
        const ages_gplay_cond_slot_def s = {type, data_type, uint32_t(pool.size()), uint32_t(strlen(name))};
        pool.insert(pool.end(), name, name + strlen(name));
        slots.push_back(s);
        return uint32_t(slots.size() - 1);
    }
    ages_gplay_cond_def& condition(uint32_t kind, uint32_t slot_a, uint32_t op = AGES_GPLAY_COND_OP_AND,
                                   uint32_t depth = 0)
    {
        ages_gplay_cond_def c = {};
        c.kind = kind;
        c.slot_a = slot_a;
        c.op = op;
        c.expression_depth = depth;
        conditions.push_back(c);
        return conditions.back();
    }
    ages_gplay_cond_def& equals(uint32_t slot_a, int32_t x, uint32_t op = AGES_GPLAY_COND_OP_AND, uint32_t depth = 0)
    {
        ages_gplay_cond_def& c = condition(AGES_GPLAY_COND_COMPARE, slot_a, op, depth);
        c.compare_op = AGES_GPLAY_COMPARE_EQ;
        memcpy(c.words, &x, 4);
        return c;
    }
    Bytes build() const
    {
        ages_gplay_cond_header h = {AGES_GPLAY_COND_MAGIC, AGES_GPLAY_ASSET_VERSION, 0, uint32_t(slots.size()),
                                    uint32_t(conditions.size()), uint32_t(pool.size())};
        const size_t padded = (pool.size() + 3u) & ~size_t(3);
        h.total_size = uint32_t(sizeof(h) + slots.size() * sizeof(ages_gplay_cond_slot_def)
                                + conditions.size() * sizeof(ages_gplay_cond_def) + padded);
        Bytes b;
        append(b, h);
        for (const auto& s : slots) append(b, s);
        for (const auto& c : conditions) append(b, c);
        b.insert(b.end(), pool.begin(), pool.end());
        b.resize(h.total_size, 0);
        return b;
    }
};

}  // namespace gptest

#endif
