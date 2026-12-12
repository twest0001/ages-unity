// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "custom" plugin's context and records.
#pragma once

#include <string.h>

#include "ages/core/core.hpp"
#include "ages/epic/custom_vm.h"

namespace ages {
namespace custom {

struct ModelEntry {
    ages_asset_id id;
    Model model;
    void* owned;     // the library's copy, or nullptr when the host's bytes are retained
};

// One explicitly set parameter. Values are kept by name, so a re-cooked model
// with the same parameter names keeps them.
struct StoredValue {
    uint32_t name_id;
    uint32_t _pad;
    ages_custom_value value;
};

struct Instance {
    ages_asset_id model;
    uint32_t state;
    uint32_t count, capacity;
    StoredValue* values;
};

struct Build {
    Vm vm;
    ages_asset_id model = 0;
    int32_t state = AGES_CUSTOM_BUILD_RUNNING;
    ages_result result = AGES_OK;
    uint64_t time_ns = 0;
};

}  // namespace custom
}  // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ages_custom_config config;
    // Records are allocated one by one: a Vm keeps a pointer to its Model.
    ::ages::Array<::ages::custom::ModelEntry*> models;
    ::ages::HandlePool instances, builds;
    ::ages::Array<::ages::custom::Instance> instance_data;  // by HandlePool::index
    ::ages::Array<::ages::custom::Build*> build_data;       // by HandlePool::index

    explicit ages_plugin_ctx(::ages::Host h) : host(h), config()
    {
        config.size = sizeof(config);
        config.version = AGES_CUSTOM_CONFIG_VERSION;
        models.init(h);
        instances.init(h);
        builds.init(h);
        instance_data.init(h);
        build_data.init(h);
    }

    ::ages::custom::ModelEntry* model(ages_asset_id id)
    {
        for (::ages::custom::ModelEntry* e : models)
            if (e->id == id) return e;
        return nullptr;
    }
    ::ages::custom::Instance* instance(ages_custom_instance h)
    {
        return instances.valid(h.id) ? &instance_data[::ages::HandlePool::index(h.id)] : nullptr;
    }
    ::ages::custom::Build* build(ages_custom_build h)
    {
        return builds.valid(h.id) ? build_data[::ages::HandlePool::index(h.id)] : nullptr;
    }
};

namespace ages {
namespace custom {

// Frees models, instances and builds (shutdown, and a failed state load).
void clear_state(ages_plugin_ctx* ctx, bool keep_models);
// Adds or replaces a stored value.
bool store_value(ages_plugin_ctx* ctx, Instance& instance, uint32_t name_id, const ages_custom_value& value);

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size);
extern const ages_custom_api kApi;

}  // namespace custom
}  // namespace ages
