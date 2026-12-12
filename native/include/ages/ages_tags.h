/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_tags.h - hierarchical tags: ids, inline sets, and the "tags" tool library.
 *
 * Lead-owned contract (docs/systems/ability/DESIGN.md section 3). Our own code
 * (AGES licence). Change only via the lead; after the first commit, append only.
 *
 * Two build products share one implementation (native/epic/tags/, which is
 * ported from UE 5.9 GameplayTags and is EULA-only):
 *   - ages_tags_static: an internal static library linked into every system that
 *     uses tags (ability, sobj, ...). Its C++ API never crosses the ABI.
 *   - ages_tags: a small plugin (system name "tags") for hosts and editors:
 *     build and inspect dictionaries, compile and describe queries, build cue
 *     routing tables. It holds one loaded dictionary per context.
 * The binary formats of dictionaries, queries and cue routes are defined in
 * native/epic/tags/include/ages/epic/ages_tags_defs.h (derived, EULA-only).
 *
 * Tag ids. A tag is named by its full dotted name ("Status.Debuff.Stun"). Its
 * id is ages_tag_id(name): FNV-1a over the UTF-8 bytes with ASCII A-Z folded to
 * lower case, so ids are case-insensitive like the original. Id 0 is "no tag".
 * A dictionary build fails (AGES_ERR_STATE, logged) if two distinct names hash
 * to the same id or a name hashes to 0. Ids are stable across dictionary edits,
 * hot swaps and save games; the dense "net index" is only for wire formats.
 *
 * Matching. "A.B" matches query tag "A" (parents match); "exact" variants do
 * not. A container's parent closure is computed by the library from the
 * loaded dictionary; hosts pass explicit tags only.
 *
 * Threading: MAIN, READ and RANGE as in docs/ARCHITECTURE.md section 4.
 */
#ifndef AGES_TAGS_H
#define AGES_TAGS_H

#include "ages_plugin.h" /* ages_plugin_ctx */

AGES_BEGIN_C

#define AGES_TAGS_API_MAJOR 1u
#define AGES_TAGS_API_MINOR 0u
#define AGES_TAG_NONE 0u

/* Case-insensitive tag id. Every binding must reproduce this bit for bit. */
static inline uint32_t ages_tag_id(const char* utf8)
{
    uint32_t h = 2166136261u;
    while (*utf8) {
        uint8_t c = (uint8_t)*utf8++;
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32);
        h ^= c; h *= 16777619u;
    }
    return h;
}

/* Up to 7 explicit tags inline (events, slots, small definitions). 32 bytes. */
#define AGES_TAG_SET_MAX 7u
typedef struct ages_tag_set {
    uint32_t count;                 /* 0..AGES_TAG_SET_MAX */
    uint32_t ids[7];
} ages_tag_set;
AGES_ASSERT_SIZE(ages_tag_set, 32);

/* ---- dictionary building ------------------------------------------------ */
/* ages_tag_source.flags */
#define AGES_TAG_COMMON_REPLICATED 1u /* gets one of the lowest net indexes (short on the wire) */

/* One authored tag. Parents ("A" and "A.B" for "A.B.C") are added implicitly. */
typedef struct ages_tag_source {
    const char* name;               /* UTF-8 full name, NUL-terminated; [A-Za-z0-9_.-] segments */
    uint32_t    flags;              /* AGES_TAG_* */
    uint32_t    _pad0;
} ages_tag_source;
AGES_ASSERT_SIZE(ages_tag_source, 16);

/* dict_build flags */
#define AGES_TAGS_BUILD_KEEP_NAMES 1u /* keep the name pool (editor, debugging); players may strip it */

typedef struct ages_tag_info {
    uint32_t size; uint32_t version;  /* AGES_TAG_INFO_VERSION */
    uint32_t id;
    uint32_t parent_id;               /* AGES_TAG_NONE for a root tag */
    uint32_t net_index;               /* dense, 0-based, identical on every peer with the same dictionary */
    uint32_t depth;                   /* 0 for a root tag */
    uint32_t child_count;             /* direct children */
    uint32_t flags;                   /* AGES_TAG_* as authored (implicit parents: 0) */
    const char* name;                 /* full name; null if the dictionary has no names; valid until the next dict_load */
} ages_tag_info;
#define AGES_TAG_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_tag_info, 40);

/* container_match modes */
#define AGES_TAGS_HAS_ANY        0 /* a has any of b (parents of a count) */
#define AGES_TAGS_HAS_ALL        1 /* a has all of b (parents of a count) */
#define AGES_TAGS_HAS_ANY_EXACT  2
#define AGES_TAGS_HAS_ALL_EXACT  3

/* ---- function table of the "tags" plugin ------------------------------- */
typedef struct ages_tags_api {
    uint32_t size; uint32_t version;  /* version = AGES_TAGS_API_MINOR */

    /* MAIN. Build a dictionary blob (ages_tags_defs.h format) from authored tags.
     * Duplicates (case-insensitive) are merged; their flags are OR-ed. */
    ages_result (AGES_CALL *dict_build)(ages_plugin_ctx* ctx, const ages_tag_source* tags, uint32_t count,
                                        uint32_t build_flags, const ages_writer* out_blob);
    /* MAIN. Validate a dictionary blob and make it this context's dictionary
     * (copied). Replaces any previous one. */
    ages_result (AGES_CALL *dict_load)(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);
    /* READ. AGES_ERR_NOT_FOUND if the id is not in the loaded dictionary. */
    ages_result (AGES_CALL *dict_info)(ages_plugin_ctx* ctx, uint32_t tag_id, ages_tag_info* out);
    /* READ. Name lookup through the id (case-insensitive). */
    ages_result (AGES_CALL *dict_find)(ages_plugin_ctx* ctx, const char* utf8_name, uint32_t* out_tag_id);
    /* READ. Tag count and the dictionary hash peers compare before exchanging net indexes. */
    ages_result (AGES_CALL *dict_summary)(ages_plugin_ctx* ctx, uint32_t* out_count, uint32_t* out_hash);
    /* READ. Direct children of a tag (AGES_TAG_NONE lists the roots), in net-index order. */
    ages_result (AGES_CALL *dict_children)(ages_plugin_ctx* ctx, uint32_t tag_id, uint32_t* out_ids,
                                           uint32_t capacity, uint32_t* out_count);
    /* READ. Tag id <-> net index. */
    ages_result (AGES_CALL *net_index_of)(ages_plugin_ctx* ctx, uint32_t tag_id, uint32_t* out_net_index);
    ages_result (AGES_CALL *tag_of_net_index)(ages_plugin_ctx* ctx, uint32_t net_index, uint32_t* out_tag_id);

    /* MAIN. Compile an expression tree (ages_tagq_expr[], root first; see
     * ages_tags_defs.h) plus the tag ids it references into a query blob. */
    ages_result (AGES_CALL *query_build)(ages_plugin_ctx* ctx, const void* exprs, uint32_t expr_count,
                                         const uint32_t* tag_ids, uint32_t tag_count, const ages_writer* out_blob);
    /* READ. Evaluate a query blob against explicit tags (parents are added). */
    ages_result (AGES_CALL *query_eval)(ages_plugin_ctx* ctx, const void* query_blob, uint64_t query_size,
                                        const uint32_t* tag_ids, uint32_t tag_count, int32_t* out_match);
    /* READ. Human-readable description, e.g. "ALL( ANY(A.B, C), NONE(D) )". out_len excludes the NUL;
     * AGES_ERR_BUFFER_TOO_SMALL sets out_len to the size needed. */
    ages_result (AGES_CALL *query_describe)(ages_plugin_ctx* ctx, const void* query_blob, uint64_t query_size,
                                            char* out_utf8, uint32_t capacity, uint32_t* out_len);
    /* READ. Every tag id a query references (for subscribing to tag changes). */
    ages_result (AGES_CALL *query_tags)(ages_plugin_ctx* ctx, const void* query_blob, uint64_t query_size,
                                        uint32_t* out_ids, uint32_t capacity, uint32_t* out_count);

    /* READ. Explicit tags -> explicit tags plus all parents, sorted by net index, unique. */
    ages_result (AGES_CALL *container_expand)(ages_plugin_ctx* ctx, const uint32_t* tag_ids, uint32_t count,
                                              uint32_t* out_ids, uint32_t capacity, uint32_t* out_count);
    /* READ. Container test with AGES_TAGS_HAS_* (b is always matched exactly). */
    ages_result (AGES_CALL *container_match)(ages_plugin_ctx* ctx, const uint32_t* a, uint32_t a_count,
                                             const uint32_t* b, uint32_t b_count, int32_t mode, int32_t* out_match);

    /* MAIN. Cue routing table: every dictionary tag under root_tag maps to the
     * index of the handler registered for it or for its nearest ancestor below
     * root_tag (-1 if none). handler_tags[i] is handler i. */
    ages_result (AGES_CALL *cue_routes_build)(ages_plugin_ctx* ctx, uint32_t root_tag, const uint32_t* handler_tags,
                                              uint32_t handler_count, const ages_writer* out_blob);
    /* READ. Look one tag up in a routes blob. -1 if unrouted. */
    ages_result (AGES_CALL *cue_route_find)(ages_plugin_ctx* ctx, const void* routes_blob, uint64_t routes_size,
                                            uint32_t tag_id, int32_t* out_handler);
} ages_tags_api;
AGES_ASSERT_SIZE(ages_tags_api, 8 + 16 * 8);

AGES_END_C

#endif /* AGES_TAGS_H */
