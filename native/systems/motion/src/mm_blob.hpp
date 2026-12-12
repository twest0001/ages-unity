// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Motion-matching asset blobs: feature schema (AMSC) and search database
// (AMDB). Both are flat: an ages_asset_header, a fixed head, then arrays at
// 16-byte aligned offsets from the blob start.
#ifndef AGES_MOTION_MM_BLOB_HPP
#define AGES_MOTION_MM_BLOB_HPP

#include <stdint.h>

#include "ages/ages_anim_types.h"
#include "ages/ages_motion.h"
#include "ages/epic/ages_motion_defs.h"
#include "kdtree.hpp"

namespace ages {
namespace motion {
namespace mm {

constexpr uint32_t kSchemaBlobVersion = 1;
constexpr uint32_t kDatabaseBlobVersion = 1;
constexpr uint32_t kMaxDims = 512;
constexpr uint32_t kMaxChannels = 256;  // flattened
constexpr uint32_t kMaxEntries = 4096;
constexpr uint32_t kMaxPoses = 1u << 20;
constexpr uint32_t kMaxPcaComponents = 128;

// Channel flags.
constexpr uint32_t kChannelNormalize = 1u;        // velocity: direction only
constexpr uint32_t kChannelTrajectory = 2u;       // samples the root path
constexpr uint32_t kChannelCharacterSpace = 4u;   // velocity relative to the moving origin
constexpr uint32_t kChannelLength = 8u;           // values are lengths in host units

// One feature channel after groups, trajectory samples and pose bones have been
// flattened.
struct Channel {
    int32_t kind;  // AGES_MM_CH_* (never TRAJECTORY, POSE or GROUP)
    uint32_t flags;
    int32_t stripping;  // AGES_MM_STRIP_*
    int32_t bone;       // sampled bone (crossed legs: left foot)
    int32_t origin_bone;  // (crossed legs: right foot)
    int32_t bone2;        // crossed legs: left thigh
    int32_t bone3;        // crossed legs: right thigh
    int32_t input_query_pose;  // AGES_MM_QUERY_*
    float sample_time_offset;
    float origin_time_offset;
    float weight;
    uint32_t name_id;  // curve or event name
    ages_vec3 axis;    // heading: the axis rotated by the bone
    uint32_t data_offset;
    uint32_t cardinality;
    uint32_t top_channel;  // index among the descriptor's top-level channels
    uint32_t _pad0;
};
static_assert(sizeof(Channel) == 76, "layout");

struct SchemaHead {
    uint64_t skeleton_hash;
    float sample_rate;
    int32_t preprocessor;
    int32_t mirror_axis;  // AGES_AXIS_*
    ages_vec3 mirror_normal;
    uint32_t bone_count;
    uint32_t dims;
    uint32_t channel_count;
    uint32_t channels;  // Channel[channel_count]
    uint32_t mirror;    // int32[bone_count]: partner of each bone (itself if none)
    uint32_t ref_rotations;  // ages_quat[bone_count]: model-space reference rotations
};

struct DatabaseEntry {
    ages_asset_id clip;
    uint64_t clip_hash;
    float sample_start, sample_end;
    int32_t mirror;
    uint32_t flags;  // AGES_MM_ENTRY_*
    uint32_t tag;
    uint32_t _pad0;
};
static_assert(sizeof(DatabaseEntry) == 40, "layout");

// A contiguous run of indexed poses from one entry.
struct Range {
    uint32_t entry;
    uint32_t mirrored;
    uint32_t looping;
    uint32_t disable_reselection;
    uint32_t first_pose;
    uint32_t pose_count;
    int32_t first_sample;  // sample time = (first_sample + i) / sample_rate
    uint32_t _pad0;
};
static_assert(sizeof(Range) == 32, "layout");

constexpr uint32_t kPoseBlockTransition = 1u;

struct PoseMeta {
    float cost_addend;
    uint32_t flags;  // kPose*
    uint32_t range;
};
static_assert(sizeof(PoseMeta) == 12, "layout");

// Vantage-point tree node: a point, the median distance of its children, and
// the children (-1 = none). inner holds distances <= radius.
struct VpNode {
    uint32_t pose;
    float radius;
    int32_t inner;
    int32_t outer;
};
static_assert(sizeof(VpNode) == 16, "layout");

struct DatabaseHead {
    ages_asset_id schema;
    uint64_t schema_hash;
    uint64_t skeleton_hash;
    uint32_t entry_count;
    uint32_t range_count;
    uint32_t pose_count;
    uint32_t dims;
    int32_t search_mode;
    uint32_t pca_components;
    uint32_t leaf_size;
    uint32_t query_neighbors;
    float continuing_pose_cost_bias;
    float base_cost_bias;
    float looping_cost_bias;
    float min_cost_addend;
    uint32_t kd_node_count;
    uint32_t kd_point_count;  // poses in the tree (block-transition poses are left out)
    uint32_t vp_node_count;
    uint32_t entries;       // DatabaseEntry[entry_count]
    uint32_t ranges;        // Range[range_count]
    uint32_t values;        // float[pose_count * dims]
    uint32_t weights_sqrt;  // float[dims]
    uint32_t meta;          // PoseMeta[pose_count]
    uint32_t pca_mean;      // float[dims]               (PCA/KD only)
    uint32_t pca_projection;  // float[components * dims]
    uint32_t pca_values;      // float[kd_point_count * components]
    uint32_t kd_nodes;        // KdNode[kd_node_count]
    uint32_t kd_order;        // uint32[kd_point_count]
    uint32_t kd_pose;         // uint32[kd_point_count]: pose of each tree point
    uint32_t vp_nodes;        // VpNode[vp_node_count] (VP-tree only), root first
};

struct SchemaView {
    uint64_t content_hash = 0;
    const SchemaHead* head = nullptr;
    const Channel* channels = nullptr;
    const int32_t* mirror = nullptr;
    const ages_quat* ref_rotations = nullptr;
};

struct DatabaseView {
    uint64_t content_hash = 0;
    const DatabaseHead* head = nullptr;
    const DatabaseEntry* entries = nullptr;
    const Range* ranges = nullptr;
    const float* values = nullptr;
    const float* weights_sqrt = nullptr;
    const PoseMeta* meta = nullptr;
    const float* pca_mean = nullptr;
    const float* pca_projection = nullptr;
    const float* pca_values = nullptr;
    const KdNode* kd_nodes = nullptr;
    const uint32_t* kd_order = nullptr;
    const uint32_t* kd_pose = nullptr;
    const VpNode* vp_nodes = nullptr;
};

// Dimensions of a stripped vector.
inline uint32_t stripped_cardinality(int32_t stripping)
{
    return stripping == AGES_MM_STRIP_HORIZONTAL ? 1u : stripping == AGES_MM_STRIP_VERTICAL ? 2u : 3u;
}

// Full validation of untrusted blobs (pointer 16-byte aligned).
ages_result schema_open(const void* blob, uint64_t size, SchemaView* out);
ages_result database_open(const void* blob, uint64_t size, DatabaseView* out);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
