// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GameplayTags/Classes/GameplayTagContainer.h (EGameplayTagQueryExprType,
//           EGameplayTagQueryStreamVersion, FGameplayTagQuery token stream);
//           Engine/Source/Runtime/GameplayTags/Private/GameplayTagsManager.cpp (ConstructNetIndex ordering);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayCueSet.h (cue tag routing)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Binary formats used by ages_tags (native/include/ages/ages_tags.h): the tag
 * dictionary, compiled tag queries, and cue routing tables. All blobs are
 * little-endian, 8-byte aligned at the start, and untrusted on load: every
 * offset and count is validated (AGES_ERR_CORRUPT_DATA). */
#ifndef AGES_EPIC_TAGS_DEFS_H
#define AGES_EPIC_TAGS_DEFS_H

#include "ages/ages_plugin.h" /* AGES_FOURCC */
#include "ages/ages_tags.h"

AGES_BEGIN_C

/* ---- query expression types (values of EGameplayTagQueryExprType) ---------- */
#define AGES_TAGQ_UNDEFINED            0
#define AGES_TAGQ_ANY_TAGS_MATCH       1
#define AGES_TAGQ_ALL_TAGS_MATCH       2
#define AGES_TAGQ_NO_TAGS_MATCH        3
#define AGES_TAGQ_ANY_EXPR_MATCH       4
#define AGES_TAGQ_ALL_EXPR_MATCH       5
#define AGES_TAGQ_NO_EXPR_MATCH        6
#define AGES_TAGQ_ANY_TAGS_EXACT_MATCH 7
#define AGES_TAGQ_ALL_TAGS_EXACT_MATCH 8

/* Token stream version (EGameplayTagQueryStreamVersion::InitialVersion). */
#define AGES_TAGQ_STREAM_VERSION 0u
/* Each count in the stream is one byte; a query references at most 255 tags. */
#define AGES_TAGQ_MAX_TAGS     255u
#define AGES_TAGQ_MAX_CHILDREN 255u

/* Input to ages_tags_api.query_build: a flat expression tree, root at index 0.
 *   *_TAGS_* types: operands are tag_ids[first .. first+count)
 *   *_EXPR_* types: operands are exprs[first .. first+count) (indexes > own index)
 * An empty query is expr_count == 0 (matches nothing, like an empty FGameplayTagQuery). */
typedef struct ages_tagq_expr {
    int32_t  type;   /* AGES_TAGQ_* */
    uint32_t first;
    uint32_t count;  /* <= AGES_TAGQ_MAX_CHILDREN */
    uint32_t _pad0;
} ages_tagq_expr;
AGES_ASSERT_SIZE(ages_tagq_expr, 16);

/* ---- compiled query blob ('AGTQ') ------------------------------------------
 * [ages_tagq_blob_header][uint8 tokens[token_count], zero-padded to 4][uint32 tag_ids[tag_count]]
 * Tokens follow FGameplayTagQuery::QueryTokenStream exactly:
 *   [stream version][has root expr 0/1] then recursively per expr:
 *   [expr type] then either [num tags][tag index...] or [num exprs][expr...]
 * where a tag index is a position in this blob's tag_ids (the original uses the
 * query's TagDictionary the same way). Evaluation reads the whole stream even
 * after short-circuiting, as the original does. */
#define AGES_TAGQ_MAGIC   AGES_FOURCC('A','G','T','Q')
#define AGES_TAGQ_VERSION 1u
typedef struct ages_tagq_blob_header {
    uint32_t magic;        /* AGES_TAGQ_MAGIC */
    uint32_t version;      /* AGES_TAGQ_VERSION (blob layout, not the token stream version) */
    uint32_t token_count;
    uint32_t tag_count;    /* <= AGES_TAGQ_MAX_TAGS */
    uint32_t total_size;   /* bytes, header included */
    uint32_t _pad0;
} ages_tagq_blob_header;
AGES_ASSERT_SIZE(ages_tagq_blob_header, 24);

/* ---- dictionary blob ('AGTD') ----------------------------------------------
 * [header][ages_tagd_entry entries[tag_count]] in net-index order
 * [ages_tagd_lookup lookup[tag_count]] sorted by id (binary search for id -> net index)
 * [uint32 children[tag_count]] net indexes; entry.child_begin indexes this array
 * [char names[name_pool_size]] NUL-terminated full names (absent unless KEEP_NAMES)
 *
 * Net index order is ConstructNetIndex: all tags (explicit and implicit
 * parents) sorted by full name, case-insensitive ascending; then for each
 * AGES_TAG_COMMON_REPLICATED tag, in the order of that same sort, swap it into
 * the next position from 0 (CommonlyReplicatedTags first). Invalid net index is
 * tag_count + 1 (InvalidTagNetIndex). The hash plays the role of
 * NetworkGameplayTagNodeIndexHash but is our own definition: 32-bit FNV-1a
 * (as ages_tag_id) over every lower-cased full name followed by one 0 byte, in
 * net order. Peers compare it for equality before exchanging net indexes. */
#define AGES_TAGD_MAGIC     AGES_FOURCC('A','G','T','D')
#define AGES_TAGD_VERSION   1u
#define AGES_TAGD_NO_PARENT 0xFFFFFFFFu
/* header flags */
#define AGES_TAGD_HAS_NAMES 1u

typedef struct ages_tagd_header {
    uint32_t magic;          /* AGES_TAGD_MAGIC */
    uint32_t version;        /* AGES_TAGD_VERSION */
    uint32_t tag_count;
    uint32_t common_count;   /* tags flagged AGES_TAG_COMMON_REPLICATED (net indexes 0..common_count-1) */
    uint32_t hash;           /* see above */
    uint32_t flags;          /* AGES_TAGD_* */
    uint32_t max_depth;
    uint32_t name_pool_size;
    uint64_t entries_offset; /* from blob start; each section 8-byte aligned */
    uint64_t lookup_offset;
    uint64_t children_offset;
    uint64_t names_offset;   /* 0 without names */
    uint64_t total_size;
    uint64_t _reserved0;
} ages_tagd_header;
AGES_ASSERT_SIZE(ages_tagd_header, 80);

typedef struct ages_tagd_entry {
    uint32_t id;             /* ages_tag_id(name) */
    uint32_t parent;         /* net index or AGES_TAGD_NO_PARENT */
    uint32_t depth;
    uint32_t child_begin;    /* into children[] */
    uint32_t child_count;
    uint32_t name_offset;    /* into names[]; 0 without names */
    uint32_t name_len;       /* bytes, NUL excluded */
    uint32_t flags;          /* AGES_TAG_* as authored */
} ages_tagd_entry;
AGES_ASSERT_SIZE(ages_tagd_entry, 32);

typedef struct ages_tagd_lookup {
    uint32_t id;
    uint32_t net_index;
} ages_tagd_lookup;
AGES_ASSERT_SIZE(ages_tagd_lookup, 8);

/* ---- cue routing blob ('AGCR') ---------------------------------------------
 * The GameplayCueSet acceleration map: every dictionary tag at or under
 * root_tag maps to the handler registered for it, else the one registered for
 * its nearest ancestor that is still under root_tag, else -1. A miss for an
 * unknown tag id is -1. [header][ages_cue_route entries[count]] sorted by tag_id. */
#define AGES_CUER_MAGIC   AGES_FOURCC('A','G','C','R')
#define AGES_CUER_VERSION 1u
typedef struct ages_cuer_header {
    uint32_t magic;          /* AGES_CUER_MAGIC */
    uint32_t version;        /* AGES_CUER_VERSION */
    uint32_t root_tag;       /* e.g. ages_tag_id("Cue") */
    uint32_t count;
    uint32_t handler_count;
    uint32_t dict_hash;      /* hash of the dictionary it was built from */
} ages_cuer_header;
AGES_ASSERT_SIZE(ages_cuer_header, 24);

typedef struct ages_cue_route {
    uint32_t tag_id;
    int32_t  handler;        /* index into the handler list, or -1 */
} ages_cue_route;
AGES_ASSERT_SIZE(ages_cue_route, 8);

AGES_END_C

#endif /* AGES_EPIC_TAGS_DEFS_H */
