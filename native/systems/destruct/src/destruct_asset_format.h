/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * The cooked collection blob. Written by builder_cook (Track B), read by
 * asset_register (Track A). Lead-owned: both tracks depend on it.
 *
 * Little-endian, no pointers. The header is followed by the sections it points
 * to; every offset is from the start of the blob and is a multiple of 8, and the
 * sections appear in the order of the offset fields, zero-padded in between.
 * The same builder operations and cook desc give the same bytes (no timestamps,
 * no uninitialised padding).
 *
 * The reader treats the blob as untrusted and checks, before using anything:
 *   magic, version, total_size == blob size, crc32;
 *   1 <= node_count <= AGES_DESTRUCT_MAX_NODES, and each section inside the blob;
 *   node 0 is the only node with parent INDEX_NONE; parent < index;
 *   children are the contiguous range [first_child, first_child + child_count),
 *   each of whose parent is this node; level = parent's level + 1 <
 *   AGES_DESTRUCT_MAX_LEVELS; LEAF set exactly when child_count == 0;
 *   hull ranges inside hull_point_count, at most AGES_DESTRUCT_MAX_HULL_POINTS;
 *   edges: a < b < node_count, same parent, sorted by (a, b), no duplicates;
 *   every float finite, mass and volume >= 0, settings within their ranges.
 *
 * With AGES_DESTRUCT_ASSET_HAS_PARTS in flags, a parts section follows the hull
 * points at the next multiple of 8: one uint32_t point count per convex part, for
 * every node with hull_part_count >= 2 in node order. A node's parts split its
 * hull range in order; their counts add up to hull_point_count, each >= 4.
 * Without the flag every hull_part_count is 0 (the bytes of a cook with no
 * concave leaf are the same as before parts existed).
 */
#ifndef AGES_DESTRUCT_ASSET_FORMAT_H
#define AGES_DESTRUCT_ASSET_FORMAT_H

#include "ages/ages_destruct.h"

#define AGES_DESTRUCT_ASSET_MAGIC   0x43444741u /* "AGDC" */
#define AGES_DESTRUCT_ASSET_VERSION 1u
#define AGES_DESTRUCT_ASSET_HAS_PARTS 1u

typedef struct ages_destruct_asset_header {
    uint32_t magic;
    uint32_t version;
    uint64_t total_size;
    uint32_t crc32;            /* IEEE CRC-32 of every byte after the header */
    uint32_t flags;            /* AGES_DESTRUCT_ASSET_HAS_PARTS or 0 */
    uint32_t node_count;
    uint32_t edge_count;
    uint32_t hull_point_count;
    float meters_per_unit;     /* the cooking host's ages_space value */
    uint64_t settings_offset;  /* one ages_destruct_cook_desc */
    uint64_t nodes_offset;     /* ages_destruct_node[node_count] */
    uint64_t edges_offset;     /* ages_destruct_edge[edge_count] */
    uint64_t hull_offset;      /* ages_vec3[hull_point_count] */
    uint64_t content_hash;     /* FNV-1a 64 of every byte after the header */
} ages_destruct_asset_header;
AGES_ASSERT_SIZE(ages_destruct_asset_header, 80);

#endif /* AGES_DESTRUCT_ASSET_FORMAT_H */
