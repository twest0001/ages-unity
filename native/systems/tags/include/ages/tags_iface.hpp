// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal C++ API of the tag library (docs/systems/ability/DESIGN.md section 2.1).
// Never crosses the C ABI. Implemented in native/epic/tags/src (derived code).
#ifndef AGES_TAGS_IFACE_HPP
#define AGES_TAGS_IFACE_HPP

#include "ages/ages_tags.h"
#include "ages/core/array.hpp"

namespace ages {
namespace tags {

template <class T>
using Vec = ages::Array<T>;

struct Span {
    const uint32_t* ids = nullptr;  // sorted ascending by id, unique (container tests rely on it)
    uint32_t count = 0;
};

struct Log {
    Host host;
    const char* system;
};

// Dictionary (AGTD): validated view over a host-owned blob copy that outlives it.
struct Dictionary {
    ages_result load(const void* blob, uint64_t size);  // validates every offset
    void unload() { blob_ = nullptr; }
    bool loaded() const { return blob_ != nullptr; }
    uint32_t count() const;
    uint32_t hash() const;
    bool contains(uint32_t id) const;
    uint32_t parent(uint32_t id) const;       // AGES_TAG_NONE for roots and unknown ids
    uint32_t net_index(uint32_t id) const;    // count()+1 if unknown
    uint32_t id_at_net(uint32_t net) const;   // AGES_TAG_NONE if out of range
    // explicit -> explicit + all parents, sorted by id, unique; returns the needed
    // count (writes nothing past capacity).
    uint32_t expand(Span in, uint32_t* out, uint32_t capacity) const;
    // Tag details for tools. False if unknown. name is null without a name pool.
    bool info(uint32_t id, ages_tag_info* out) const;
    // Direct children (AGES_TAG_NONE = roots) in net order; returns the count.
    uint32_t children(uint32_t id, uint32_t* out, uint32_t capacity) const;

private:
    uint32_t find(uint32_t id) const;  // net index or UINT32_MAX
    const uint8_t* blob_ = nullptr;
};

ages_result dictionary_build(const ages_tag_source*, uint32_t n, uint32_t flags, const ages_writer*, Log&);

// Container tests. "expanded" = explicit + parents; "b" is matched exactly.
bool contains(Span sorted, uint32_t id);
bool has_any(Span expanded_a, Span b);
bool has_all(Span expanded_a, Span b);
bool has_any_exact(Span explicit_a, Span b);
bool has_all_exact(Span explicit_a, Span b);

// Query (AGTQ). exprs are ages_tagq_expr[] (ages_tags_defs.h).
ages_result query_validate(const void* blob, uint64_t size);
bool query_eval(const void* blob, Span explicit_tags, Span expanded_tags);  // validated blob; empty query: false
ages_result query_build(const void* exprs, uint32_t expr_count, const uint32_t* tag_ids, uint32_t tag_count,
                        Host host, const ages_writer*);
bool query_is_empty(const void* blob);
// Tag ids referenced by a validated query; returns the count.
uint32_t query_tags(const void* blob, uint32_t* out, uint32_t capacity);
// "ALL( ANY(A.B, C), NONE(D) )"; names from the dictionary, else #hex. Returns the length.
uint32_t query_describe(const void* blob, const Dictionary&, char* out, uint32_t capacity);

struct CountChange {
    uint32_t tag;
    int32_t old_count;  // implicit counts (tag and parents)
    int32_t new_count;
};

// FGameplayTagCountContainer: explicit and implicit counts.
class CountContainer {
public:
    void init(Host host);
    void clear();
    // Apply delta to the explicit count of tag and the implicit count of tag + parents.
    // Appends one change per implicit count that changed; the caller defers notifications.
    // False on out of memory.
    bool update(const Dictionary&, uint32_t tag, int32_t delta, Vec<CountChange>& changes);
    int32_t count(uint32_t tag) const;           // implicit (what matching uses)
    int32_t explicit_count(uint32_t tag) const;
    Span explicit_tags() const { return Span{explicit_ids_.data(), explicit_ids_.size()}; }
    Span expanded_tags() const { return Span{implicit_ids_.data(), implicit_ids_.size()}; }

private:
    Vec<uint32_t> explicit_ids_;  // sorted; parallel to explicit_counts_
    Vec<int32_t> explicit_counts_;
    Vec<uint32_t> implicit_ids_;  // sorted; parallel to implicit_counts_
    Vec<int32_t> implicit_counts_;
};

// Cue routes (AGCR).
ages_result cue_routes_build(const Dictionary&, uint32_t root, const uint32_t* handler_tags, uint32_t n,
                             Host host, const ages_writer*);
ages_result cue_routes_validate(const void* blob, uint64_t size);
int32_t cue_route_find(const void* blob, uint64_t size, uint32_t tag);  // -1 if none

}  // namespace tags
}  // namespace ages

#endif
