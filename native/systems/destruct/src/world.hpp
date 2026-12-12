// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Worlds: objects, bodies, input, the step and the op and event queues. All
// functions here are MAIN except the const queries (READ) and pieces_write (RANGE).
// Handles are checked here; struct pointers and counts are checked by the caller.
#ifndef AGES_DESTRUCT_WORLD_HPP
#define AGES_DESTRUCT_WORLD_HPP

#include "ages/core/array.hpp"
#include "ages/core/handle_pool.hpp"
#include "asset.hpp"

namespace ages::destruct {

struct Body {
    explicit Body(Host host) : members(host), shape_nodes(host), shape_members(host), shape_parts(host) {}
    uint64_t id = 0;
    uint64_t object = 0;
    uint32_t cluster_node = 0;
    Array<uint32_t> members;
    Array<uint32_t> shape_nodes;      // shape order (refresh_shapes after members change)
    Array<uint32_t> shape_members;    // index into members per shape
    Array<uint32_t> shape_parts;      // convex part of the node's hull per shape, or kWholeHull
    bool cluster_hull = false;        // one shape: the cluster node's hull
    uint64_t born = 0;                // creation order, for oldest-first culling
    float asleep_time = 0.0f;         // s asleep without a break (budget)
    float cull_time = -1.0f;          // >= 0: shrinking away under the budget, s left
    float cull_duration = 0.0f;
    bool frozen = false;              // made static by the budget
    int32_t type = AGES_DESTRUCT_BODY_DYNAMIC;
    uint32_t state_flags = 0;         // AGES_DESTRUCT_STATE_*
    ages_transform transform{};
    ages_vec3 linear_velocity{0.0f, 0.0f, 0.0f};
    ages_vec3 angular_velocity{0.0f, 0.0f, 0.0f};
    epic::RemovalState removal{0.0f, 0.0f, -1.0f}; // AGES-AXIS-OK: timers, not a vector
    float scale = 1.0f;
    bool dirty = false;               // has strain to evaluate
    bool severed = false;             // lost members to a kill: it may have come apart
};

inline constexpr uint32_t kWholeHull = 0xFFFFFFFFu; // Body::shape_parts: the node's whole hull

// Ours, beside epic::NODE_STATE_*: the node cracked (crack_ratio or RELEASE_CRACK).
inline constexpr uint8_t kNodeCracked = 8u;

struct Object {
    explicit Object(Host host) : node_flags(host), damage(host), strain(host), impulse(host), wear(host), owner(host) {}
    uint64_t id = 0;
    uint64_t asset_id = 0;
    AssetData* asset = nullptr;
    uint64_t user = 0;
    uint32_t flags = 0;               // AGES_DESTRUCT_OBJECT_*
    uint32_t state_flags = 0;         // AGES_DESTRUCT_OBJECT_STATE_*
    float damage_scale = 1.0f;
    ages_transform transform{};       // scale 1; the object's scale is `scale`
    ages_vec3 scale{1.0f, 1.0f, 1.0f};
    float volume_scale = 1.0f;        // scale.x * scale.y * scale.z
    Array<uint8_t> node_flags;        // epic::NODE_STATE_*
    Array<float> damage;              // propagated strain waiting
    Array<float> strain;              // applied this step (maximum)
    Array<float> impulse;             // contact impulses this step (sum)
    Array<float> wear;                // accumulated strain (COOK_ACCUMULATE, STRAIN_ACCUMULATE)
    Array<uint32_t> owner;            // body slot + 1 holding the node, 0 = none
    uint32_t body_count = 0;
    uint32_t released_count = 0;
};

struct Momentum {
    uint64_t body;
    uint64_t other_user;
    ages_vec3 velocity;
    uint32_t _pad0;
};

struct World {
    World(Host h, const ages_destruct_world_desc& d);
    ~World();

    Host host;
    ages_destruct_world_desc desc;
    HandlePool object_ids, body_ids;
    Array<Object*> objects;           // by slot
    Array<Body*> bodies;              // by slot
    Array<ages_destruct_op> ops;
    Array<ages_destruct_event> events;
    Array<Momentum> momentum;         // contacts since the last step
    ages_destruct_budget_desc budget{}; // size 0: none
    uint64_t next_born = 0;
    uint32_t culled_total = 0;

    Object* object(uint64_t id) const;
    Body* body(uint64_t id) const;
};

ages_result object_create(World& w, AssetData& asset, const ages_destruct_object_desc& desc, ages_destruct_object* out);
ages_result object_destroy(World& w, ages_destruct_object object);
ages_result object_info(const World& w, ages_destruct_object object, ages_destruct_object_info* out);
ages_result body_info(const World& w, ages_destruct_body body, ages_destruct_body_info* out);
ages_result body_shapes(const World& w, ages_destruct_body body, ages_destruct_body_shape* out, uint32_t capacity,
                        uint32_t* out_count);

ages_result set_body_states(World& w, const ages_destruct_body_state* states, uint32_t count);
ages_result add_contacts(World& w, const ages_destruct_contact* contacts, uint32_t count);
ages_result apply_strain(World& w, const ages_destruct_strain* strains, uint32_t count);
ages_result apply_field(World& w, const ages_destruct_field_cmd& cmd);
ages_result step(World& w, float dt);
ages_result release_nodes(World& w, const ages_destruct_release_desc& desc);
ages_result node_bits(const World& w, ages_destruct_object object, int32_t kind, uint32_t* out, uint32_t capacity,
                      uint32_t* out_count);
ages_result world_stats(const World& w, ages_destruct_world_stats* out);
ages_result node_damage(const World& w, ages_destruct_object object, float* out, uint32_t capacity, uint32_t* out_count);
ages_result object_poses(const World& w, ages_destruct_object object, ages_destruct_pose* out, uint32_t capacity,
                         uint32_t* out_count);
ages_result set_poses(World& w, ages_destruct_object object, const ages_destruct_pose* poses, uint32_t count,
                      uint32_t* out_applied);
// After members change or a world is loaded. False on OOM.
bool refresh_shapes(const World& w, const Object& o, Body& b);
// RANGE: no world, no allocation.
ages_result field_sample(const ages_destruct_field_batch& batch, uint32_t begin, uint32_t end);

ages_result drain_ops(World& w, ages_destruct_op* out, uint32_t capacity, uint32_t* out_count, uint32_t* out_remaining);
ages_result drain_events(World& w, ages_destruct_event* out, uint32_t capacity, uint32_t* out_count, uint32_t* out_remaining);

ages_result pieces_write(const World& w, const ages_destruct_pieces_batch& batch, uint32_t begin, uint32_t end);
ages_result debug_edges(const World& w, ages_destruct_object object, ages_destruct_debug_edge* out, uint32_t capacity,
                        uint32_t* out_count);

} // namespace ages::destruct

#endif
