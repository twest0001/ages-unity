// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The query half of a world: instances, frame slots, events and outputs. The
// instance engine itself is in epic/query/.
#ifndef AGES_ENVQ_QUERY_HPP
#define AGES_ENVQ_QUERY_HPP

#include "epic/query/types.hpp"

namespace ages {
namespace envq {

struct QueryWorld {
    Host host;
    HandlePool pool;
    Array<QueryInstance*> instances;  // by pool index
    Array<ages_envq_query_event> events;
    Array<uint64_t> slots;  // queries of the current frame
    uint32_t next_index = 0;  // breadth-first rotation: first pool index of the next frame

    explicit QueryWorld(Host h) : host(h), pool(h, AGES_ENVQ_MAX_QUERIES), instances(h), events(h), slots(h) {}

    QueryInstance* find(uint64_t id) const { return pool.valid(id) ? instances[HandlePool::index(id)] : nullptr; }
};

QueryWorld* queries_create(Host host);
void queries_destroy(QueryWorld* queries);

// Aborts the queries running `tpl` and drops every reference to it. MAIN.
void queries_template_removed(World& world, const Template* tpl);

ages_result query_run(World& world, const Template* tpl, const ages_envq_run_desc& desc, ages_envq_query* out);
ages_result query_abort(World& world, ages_envq_query query);
ages_result query_release(World& world, ages_envq_query query);
ages_result query_frame_begin(World& world, uint32_t* out_slot_count);
ages_result query_frame_slots(const World& world, ages_envq_query* out, uint32_t capacity, uint32_t* out_count);
ages_result query_step_range(World& world, const ages_envq_step_packet& packet, uint32_t begin, uint32_t end);
ages_result query_frame_end(World& world, uint32_t* out_finished);
ages_result query_events_drain(World& world, ages_envq_query_event* out, uint32_t capacity, uint32_t* out_count);
ages_result query_info(const World& world, ages_envq_query query, ages_envq_query_info* out);
ages_result query_results(const World& world, ages_envq_query query, ages_envq_result_item* out, uint32_t capacity,
                          uint32_t* out_count);
ages_result query_debug_tests(const World& world, ages_envq_query query, uint32_t* out, uint32_t capacity,
                              uint32_t* out_count);
ages_result query_debug_items(const World& world, ages_envq_query query, ages_envq_debug_item* out_items,
                              uint32_t item_capacity, float* out_values, uint64_t value_capacity, uint32_t* out_count);

}  // namespace envq
}  // namespace ages

#endif
