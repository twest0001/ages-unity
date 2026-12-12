/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_pcg_graph.h - the cooked graph asset blob that ages_pcg_api.asset_register
 * takes. A host engine's graph editor writes it; the library validates every
 * field (the blob is untrusted input) and compiles it.
 *
 * Our own format. Per-node settings payloads are the structs of ages_pcg_nodes.h
 * (EULA-licensed, because they mirror Unreal Engine's node settings).
 *
 * Layout: little-endian. Sections in this order, each starting on an 8-byte
 * boundary (zero padding between sections), with no other gaps:
 *   ages_pcg_graph_header
 *   ages_pcg_node_def[node_count]
 *   ages_pcg_pin_def[pin_count]
 *   ages_pcg_edge_def[edge_count]
 *   ages_pcg_param_def[param_count]
 *   ages_pcg_grid_radius[radius_count]
 *   settings section: settings_size bytes. Each node's payload starts on an
 *     8-byte boundary; variable-length arrays a payload refers to (weighted
 *     entries, point lists, option lists) also live here, addressed by offsets
 *     relative to the start of this section;
 *   string section: strings_size bytes of UTF-8, each NUL-terminated, addressed
 *     by byte offset (AGES_PCG_NONE = no string).
 * total_size equals the sum.
 *
 * Units: every length, position and extent in settings is in host units and host
 * axes, except fields whose name ends in _m (metres) and grid sizes (metres).
 * Seeds are int32. Attribute selectors are strings in the selector syntax of
 * DESIGN.md section 4.4 ("$Density", "MyAttr.X", "@Data.Biome", "@Last").
 */
#ifndef AGES_PCG_GRAPH_H
#define AGES_PCG_GRAPH_H

#include "ages/ages_pcg.h"

AGES_BEGIN_C

#define AGES_PCG_GRAPH_MAGIC   AGES_FOURCC('A', 'P', 'C', 'G')
#define AGES_PCG_GRAPH_VERSION 1u

/* Graph flags. */
#define AGES_PCG_GRAPH_HIERARCHICAL 1u /* nodes carry grid sizes (hierarchical generation) */

typedef struct ages_pcg_graph_header {
    uint32_t magic;            /* AGES_PCG_GRAPH_MAGIC */
    uint32_t version;          /* AGES_PCG_GRAPH_VERSION */
    uint32_t header_size;      /* sizeof(ages_pcg_graph_header) */
    uint32_t flags;            /* AGES_PCG_GRAPH_* */
    uint64_t total_size;       /* bytes of the whole blob */
    uint32_t node_count;       /* <= AGES_PCG_MAX_GRAPH_NODES */
    uint32_t pin_count;
    uint32_t edge_count;
    uint32_t param_count;
    uint32_t radius_count;
    uint32_t input_node;       /* index of the AGES_PCG_NODE_INPUT node */
    uint32_t output_node;      /* index of the AGES_PCG_NODE_OUTPUT node */
    uint32_t default_grid_m;   /* default partition grid (metres); AGES_PCG_GRID_UNBOUNDED = none */
    uint64_t settings_size;
    uint64_t strings_size;
    uint32_t graph_uid[4];     /* authoring id (e.g. a Graph Toolkit Hash128); opaque */
    uint32_t name;             /* string offset of the graph name */
    uint32_t _pad0;
} ages_pcg_graph_header;
AGES_ASSERT_SIZE(ages_pcg_graph_header, 96);

/* Node flags. */
#define AGES_PCG_NODEF_DISABLED 1u /* pass the first input pin's data through (as UE "disabled") */
#define AGES_PCG_NODEF_DEBUG    2u /* also emit an AGES_PCG_BATCH_DEBUG batch of its points */
#define AGES_PCG_NODEF_INSPECT  4u /* keep outputs for inspection from the first generation */
#define AGES_PCG_NODEF_NO_CACHE 8u /* never serve this node from the result cache */

typedef struct ages_pcg_node_def {
    uint32_t uid[4];           /* authoring id; echoed by the editor to map node_index back */
    uint32_t kind;             /* AGES_PCG_NODE_* (ages_pcg_nodes.h) */
    uint32_t kind_version;     /* settings struct version for that kind */
    uint64_t settings_offset;  /* into the settings section, 8-aligned */
    uint32_t settings_size;    /* bytes; may be smaller (older) or larger (newer) than this build's struct */
    uint32_t flags;            /* AGES_PCG_NODEF_* */
    int32_t  seed;             /* the node's own seed, combined with the generator's */
    uint32_t grid_m;           /* hierarchical grid of this node in metres; 0 = resolved by the compiler */
    uint32_t pin_begin;        /* this node's pins are [pin_begin, pin_begin + pin_count) */
    uint32_t pin_count;
    uint32_t title;            /* string offset (display only) */
    uint32_t _pad0;
} ages_pcg_node_def;
AGES_ASSERT_SIZE(ages_pcg_node_def, 64);

/* Pin directions and flags. */
#define AGES_PCG_PIN_IN  1
#define AGES_PCG_PIN_OUT 2

#define AGES_PCG_PINF_REQUIRED    1u  /* node is culled (with a diagnostic) if nothing is connected */
#define AGES_PCG_PINF_SINGLE_DATA 2u  /* accepts one data item only */
#define AGES_PCG_PINF_SINGLE_EDGE 4u  /* accepts one edge only */
#define AGES_PCG_PINF_DATALESS    8u  /* execution dependency only; no data flows */
#define AGES_PCG_PINF_OVERRIDE    16u /* settings override: a PARAM row overrides one settings field */
#define AGES_PCG_PINF_ADVANCED    32u /* editor hint only */

typedef struct ages_pcg_pin_def {
    uint32_t node;             /* owning node index */
    uint32_t label;            /* ages_name_id of the pin label; pins of one node have distinct labels */
    int32_t  direction;        /* AGES_PCG_PIN_IN / OUT */
    uint32_t data_mask;        /* AGES_PCG_DATA_* accepted (IN) or produced (OUT) */
    uint32_t flags;            /* AGES_PCG_PINF_* */
    uint32_t override_field;   /* OVERRIDE pins: byte offset of the field in the node's settings struct; else AGES_PCG_NONE */
} ages_pcg_pin_def;
AGES_ASSERT_SIZE(ages_pcg_pin_def, 24);

/* An edge from an OUT pin to an IN pin (pin indices into the pin array). Edge
 * order is significant: an input pin receives data in edge order, which keeps
 * results deterministic. */
typedef struct ages_pcg_edge_def {
    uint32_t from_pin;
    uint32_t to_pin;
} ages_pcg_edge_def;
AGES_ASSERT_SIZE(ages_pcg_edge_def, 8);

/* A graph (user) parameter: read with the GET_PARAM node, overridden per
 * generator (ages_pcg_generator_desc.params, matched by name_id and type). */
typedef struct ages_pcg_param_def {
    uint32_t name_id;
    int32_t  type;             /* AGES_PCG_ATTR_* */
    uint64_t default_offset;   /* into the settings section: the value in output layout
                                  (STRING: a uint32 string offset), 8-aligned */
} ages_pcg_param_def;
AGES_ASSERT_SIZE(ages_pcg_param_def, 16);

/* Runtime generation radii for one grid size (overrides the defaults of
 * 2 x grid size to generate and 1.1 x that to clean up). */
typedef struct ages_pcg_grid_radius {
    uint32_t grid_m;           /* grid size in metres, or AGES_PCG_GRID_UNBOUNDED */
    uint32_t _pad0;
    double   generation_radius; /* host units */
    double   cleanup_radius;    /* host units; >= generation_radius */
} ages_pcg_grid_radius;
AGES_ASSERT_SIZE(ages_pcg_grid_radius, 24);

AGES_END_C

#endif /* AGES_PCG_GRAPH_H */
