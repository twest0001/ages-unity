/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_sobj.h - smart objects: world objects advertise slots that agents find,
 * claim, use and release. Public C API of the "sobj" system library.
 *
 * Engine-neutral. Positions are in the host's space and units; distances are
 * plain 3D, so no axis or handedness convention is consulted.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_SOBJ_H
#define AGES_SOBJ_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_SOBJ_API_MAJOR 1u
#define AGES_SOBJ_API_MINOR 0u
#define AGES_SOBJ_STATE_SCHEMA 1u

/* Limits (also answered by desc->query). */
#define AGES_SOBJ_MAX_TAGS 7u           /* tags per list */
#define AGES_SOBJ_MAX_SLOTS 64u         /* slots per template */
#define AGES_SOBJ_MAX_OBJECTS 1048576u  /* live objects per world */
#define AGES_SOBJ_MAX_WORLDS 64u
#define AGES_SOBJ_MAX_TAG_DEFS 65536u   /* defined tags per world */

AGES_DEFINE_HANDLE(ages_sobj_world);
AGES_DEFINE_HANDLE(ages_sobj_object);
AGES_DEFINE_HANDLE(ages_sobj_claim);

/* Slot states. Bit values, so ages_sobj_query.state_mask can combine them. */
#define AGES_SOBJ_SLOT_FREE    1u
#define AGES_SOBJ_SLOT_CLAIMED 2u
#define AGES_SOBJ_SLOT_IN_USE  4u

/* A short list of tag ids, ages_tag_id(full dotted name) from ages_tags.h; same
 * layout as ages_tag_set. count <= 7, id 0 never matches. */
typedef struct ages_sobj_tags {
    uint32_t count;
    uint32_t ids[7];
} ages_sobj_tags;
AGES_ASSERT_SIZE(ages_sobj_tags, 32);

/* One node of the tag hierarchy. parent_id 0 = root tag. */
typedef struct ages_sobj_tag_def {
    uint32_t id;
    uint32_t parent_id;
} ages_sobj_tag_def;
AGES_ASSERT_SIZE(ages_sobj_tag_def, 8);

typedef struct ages_sobj_world_desc {
    uint32_t size; uint32_t version; /* AGES_SOBJ_WORLD_DESC_VERSION */
    float cell_size;                 /* spatial hash cell edge in host units; > 0 */
    uint32_t object_capacity;        /* hint, 0 = default */
    uint32_t claim_capacity;         /* hint, 0 = default */
    uint32_t event_capacity;         /* hint, 0 = default */
} ages_sobj_world_desc;
#define AGES_SOBJ_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_sobj_world_desc, 24);

typedef struct ages_sobj_slot_desc {
    ages_transform local; /* relative to the object */
    ages_sobj_tags tags;
} ages_sobj_slot_desc;
AGES_ASSERT_SIZE(ages_sobj_slot_desc, 80);

typedef struct ages_sobj_template_desc {
    uint32_t size; uint32_t version; /* AGES_SOBJ_TEMPLATE_DESC_VERSION */
    uint32_t slot_count;             /* 1..AGES_SOBJ_MAX_SLOTS */
    uint32_t _pad0;
    const ages_sobj_slot_desc* slots; /* copied by template_register */
} ages_sobj_template_desc;
#define AGES_SOBJ_TEMPLATE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_sobj_template_desc, 24);

/* A slot matches when it is in a state of state_mask, its object is enabled, it
 * is within radius, and its tags (slot tags plus the object's instance tags)
 * satisfy the three lists. A tag in a list also matches any of its descendants
 * (see tags_define). Empty require_all / require_any / exclude lists pass.
 * No result header: arrays of these are versioned by the API minor version. */
typedef struct ages_sobj_query {
    ages_vec3 center;
    float radius;          /* >= 0 */
    uint32_t state_mask;   /* AGES_SOBJ_SLOT_* bits */
    uint32_t max_results;
    ages_sobj_tags require_all;
    ages_sobj_tags require_any;
    ages_sobj_tags exclude;
} ages_sobj_query;
AGES_ASSERT_SIZE(ages_sobj_query, 120);

/* Sorted by distance_sq, then object id, then slot. */
typedef struct ages_sobj_query_result {
    ages_sobj_object object;
    uint32_t slot;
    float distance_sq;
} ages_sobj_query_result;
AGES_ASSERT_SIZE(ages_sobj_query_result, 16);

typedef struct ages_sobj_claim_request {
    ages_sobj_object object;
    uint32_t slot;
    uint32_t _pad0;
    uint64_t claimer; /* host-chosen agent id, returned by slot_get and events */
} ages_sobj_claim_request;
AGES_ASSERT_SIZE(ages_sobj_claim_request, 24);

typedef struct ages_sobj_claim_result {
    ages_sobj_claim claim; /* null unless result == AGES_OK */
    ages_result result;    /* AGES_OK, AGES_ERR_STATE (taken or disabled),
                              AGES_ERR_INVALID_HANDLE, AGES_ERR_INVALID_ARG */
    uint32_t _pad0;
} ages_sobj_claim_result;
AGES_ASSERT_SIZE(ages_sobj_claim_result, 16);

/* The caller sets size and version before slot_get. */
typedef struct ages_sobj_slot_info {
    uint32_t size; uint32_t version; /* AGES_SOBJ_SLOT_INFO_VERSION */
    ages_transform world;            /* object transform composed with the slot's local one */
    uint32_t state;                  /* AGES_SOBJ_SLOT_* */
    uint32_t enabled;                /* the object's enabled flag */
    uint64_t claimer;                /* 0 when free */
    ages_sobj_claim claim;           /* null when free */
} ages_sobj_slot_info;
#define AGES_SOBJ_SLOT_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_sobj_slot_info, 80);

#define AGES_SOBJ_EVENT_CLAIMED     1
#define AGES_SOBJ_EVENT_RELEASED    2
#define AGES_SOBJ_EVENT_INVALIDATED 3 /* the claim died with its object, slot or template change */

typedef struct ages_sobj_event {
    int32_t kind; /* AGES_SOBJ_EVENT_* */
    uint32_t slot;
    ages_sobj_object object;
    ages_sobj_claim claim;
    uint64_t claimer;
} ages_sobj_event;
AGES_ASSERT_SIZE(ages_sobj_event, 32);

typedef struct ages_sobj_api {
    uint32_t size; uint32_t version; /* sizeof(ages_sobj_api), AGES_SOBJ_API_MINOR */

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_sobj_world_desc* desc, ages_sobj_world* out_world);
    /* MAIN */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_sobj_world world);
    /* MAIN: adds to the world's tag hierarchy, all or nothing. A parent may be
     * defined later (or never: it then acts as a root). Repeating a definition
     * is a no-op. AGES_ERR_INVALID_ARG: id 0, another parent for a known id, or
     * a cycle. Undefined ids used as tags match only themselves. */
    ages_result (AGES_CALL *tags_define)(ages_plugin_ctx* ctx, ages_sobj_world world, const ages_sobj_tag_def* defs, uint32_t count);

    /* MAIN: templates belong to the context, not to a world, because the host
     * re-registers them into a fresh context before state_load (hot-swap). They
     * are not part of the state blob. Registering an existing id replaces it;
     * claims on slots that no longer exist are INVALIDATED. */
    ages_result (AGES_CALL *template_register)(ages_plugin_ctx* ctx, uint64_t template_id, const ages_sobj_template_desc* desc);
    /* MAIN: AGES_ERR_STATE while any object uses the template. */
    ages_result (AGES_CALL *template_unregister)(ages_plugin_ctx* ctx, uint64_t template_id);

    /* MAIN: tags may be null. */
    ages_result (AGES_CALL *object_create)(ages_plugin_ctx* ctx, ages_sobj_world world, uint64_t template_id,
                                           const ages_transform* transform, const ages_sobj_tags* tags,
                                           uint64_t user, ages_sobj_object* out_object);
    /* MAIN: INVALIDATED for every claimed slot. */
    ages_result (AGES_CALL *object_destroy)(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_object object);
    /* MAIN: disabling frees claimed slots (INVALIDATED) and hides the object from queries. */
    ages_result (AGES_CALL *object_set_enabled)(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_object object, uint32_t enabled);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *objects_set_transforms)(ages_plugin_ctx* ctx, ages_sobj_world world,
                                                    const ages_sobj_object* objects, const ages_transform* transforms, uint32_t count);

    /* READ: writes min(matches, query->max_results) results. If capacity is
     * smaller than that: AGES_ERR_BUFFER_TOO_SMALL, *out_count = needed. */
    ages_result (AGES_CALL *query)(ages_plugin_ctx* ctx, ages_sobj_world world, const ages_sobj_query* query,
                                   ages_sobj_query_result* out_results, uint32_t capacity, uint32_t* out_count);
    /* RANGE: runs queries[i] for i in [begin, end). Query i writes up to
     * min(max_results, per_query_capacity) results, nearest first, at element
     * i * per_query_capacity of `results` (ages_sobj_query_result) and its count
     * at element i of `counts` (uint32_t). queries->count bounds end;
     * results->count >= end * per_query_capacity; counts->count >= end. The view
     * structs are only read during the call. */
    ages_result (AGES_CALL *query_range)(ages_plugin_ctx* ctx, ages_sobj_world world, const ages_cview* queries,
                                         uint32_t begin, uint32_t end, uint32_t per_query_capacity,
                                         const ages_view* results, const ages_view* counts);

    /* MAIN: requests are applied in array order; the first request for a slot
     * wins and later ones get AGES_ERR_STATE in their result. Returns AGES_OK
     * when the batch was processed, whatever the per-request results. */
    ages_result (AGES_CALL *claim_batch)(ages_plugin_ctx* ctx, ages_sobj_world world,
                                         const ages_sobj_claim_request* requests, uint32_t count,
                                         ages_sobj_claim_result* out_results);
    /* MAIN: CLAIMED -> IN_USE. AGES_ERR_STATE if already in use. */
    ages_result (AGES_CALL *use)(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_claim claim);
    /* MAIN: frees the slot (RELEASED) from CLAIMED or IN_USE. */
    ages_result (AGES_CALL *release)(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_claim claim);
    /* READ */
    ages_result (AGES_CALL *slot_get)(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_object object,
                                      uint32_t slot, ages_sobj_slot_info* out_info);
    /* MAIN: moves up to `capacity` oldest events to `out_events`; call again
     * until *out_count < capacity. */
    ages_result (AGES_CALL *events_drain)(ages_plugin_ctx* ctx, ages_sobj_world world,
                                          ages_sobj_event* out_events, uint32_t capacity, uint32_t* out_count);
} ages_sobj_api;
AGES_ASSERT_SIZE(ages_sobj_api, 8 + 16 * 8);

AGES_END_C

#endif /* AGES_SOBJ_H */
