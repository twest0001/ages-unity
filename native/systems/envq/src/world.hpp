// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The context and its worlds: entity table (ascending id), spatial hash, team
// attitudes and tag hierarchy. The query half's private data hangs off World;
// the perception half only sees the functions of seam.hpp.
#ifndef AGES_ENVQ_WORLD_HPP
#define AGES_ENVQ_WORLD_HPP

#include "ages/core/core.hpp"
#include "seam.hpp"
#include "space.hpp"

struct ages_plugin_ctx;

namespace ages {
namespace envq {

struct QueryWorld;  // query.hpp
struct Template;    // templates.hpp

struct GridEntry {
    uint64_t cell;   // packed cell coordinates
    uint32_t index;  // into World::entities
    uint32_t _pad0;
};

struct AttitudeRec {
    uint32_t pair;  // team_a << 8 | team_b
    int32_t attitude;
};

struct World {
    Host host;
    ages_envq_world self{};
    ages_envq_world_desc desc{};  // resolved: no zero tuning field is left
    Space space;
    Array<Entity> entities;       // ascending id
    Array<GridEntry> grid;        // sorted by (cell, index); rebuilt by entity calls
    Array<AttitudeRec> attitudes; // sorted by pair
    TagTable tags;
    Perception* perception = nullptr;
    QueryWorld* queries = nullptr;

    World(Host h, const ages_envq_world_desc& d)
        : host(h), desc(d), space(h.space()), entities(h), grid(h), attitudes(h), tags(h)
    {
    }

    uint32_t lower_bound(uint64_t id) const;
    bool rebuild_grid();
};

// Validates `in` and fills every defaulted field.
ages_result world_resolve_desc(const ages_envq_world_desc& in, const Space& space, ages_envq_world_desc* out);

// Entity table changes. Each validates every row before applying any, except
// set_motion, which applies the valid rows and returns the first error.
ages_result world_entities_upsert(World& world, const ages_envq_entity_desc* rows, uint32_t count);
// `out_removed` receives the ids that existed, ascending, each once.
ages_result world_entities_remove(World& world, const uint64_t* ids, uint32_t count, Array<uint64_t>* out_removed);
ages_result world_entities_set_motion(World& world, const ages_envq_entity_motion* rows, uint32_t count);

ages_result world_attitudes_set(World& world, const ages_envq_attitude* rows, uint32_t count);
ages_result world_tags_define(World& world, const ages_envq_tag_def* defs, uint32_t count);

// World lifetime (plugin.cpp). `desc` is already resolved; the caller assigns
// the handle and stores the pointer. Null when out of memory.
World* world_new(ages_plugin_ctx& ctx, const ages_envq_world_desc& desc);
void world_free(ages_plugin_ctx& ctx, World* world);
void worlds_clear(ages_plugin_ctx& ctx);

}  // namespace envq
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::HandlePool world_pool;
    ages::Array<ages::envq::World*> worlds;  // by pool index
    ages::Array<ages::envq::Template*> templates;  // ascending id

    explicit ages_plugin_ctx(ages::Host h)
        : host(h), world_pool(h, AGES_ENVQ_MAX_WORLDS), worlds(h), templates(h)
    {
    }

    ages::envq::World* world(ages_envq_world w) const
    {
        return world_pool.valid(w.id) ? worlds[ages::HandlePool::index(w.id)] : nullptr;
    }
};

#endif
