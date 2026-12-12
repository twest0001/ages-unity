// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Parsing and full validation of AMSC and AMDB blobs (untrusted bytes).
#include "mm_blob.hpp"

#include "ages/animcore/asset_blob.hpp"

namespace ages {
namespace motion {
namespace mm {

using anim::asset_array;

namespace {

constexpr uint32_t kMaxNeighbors = 1024;

bool finite(float f) { return f - f == 0.0f; }

bool all_finite(const float* v, uint64_t n)
{
    for (uint64_t i = 0; i < n; ++i)
        if (!finite(v[i])) return false;
    return true;
}

bool channel_ok(const Channel& c, uint32_t bone_count)
{
    const int32_t bones[4] = {c.bone, c.origin_bone, c.bone2, c.bone3};
    for (int32_t b : bones)
        if (b < AGES_ANIM_NO_BONE || b >= int32_t(bone_count)) return false;
    if (c.stripping < AGES_MM_STRIP_NONE || c.stripping > AGES_MM_STRIP_VERTICAL) return false;
    if (!finite(c.sample_time_offset) || !finite(c.origin_time_offset) || !(c.weight >= 0.0f) || !finite(c.weight))
        return false;
    if (!finite(c.axis.x) || !finite(c.axis.y) || !finite(c.axis.z)) return false;  // AGES-AXIS-OK: validation
    switch (c.kind) {
        case AGES_MM_CH_POSITION:
        case AGES_MM_CH_VELOCITY:
        case AGES_MM_CH_HEADING: return c.cardinality == stripped_cardinality(c.stripping);
        case AGES_MM_CH_PHASE: return c.cardinality == 2;
        case AGES_MM_CH_CURVE:
        case AGES_MM_CH_DISTANCE: return c.cardinality == 1;
        case AGES_MM_CH_PADDING: return c.cardinality >= 1 && c.cardinality <= kMaxDims;
        case AGES_MM_CH_FILTER_CROSSED_LEGS:
            return c.cardinality == 1 && c.bone >= 0 && c.origin_bone >= 0 && c.bone2 >= 0 && c.bone3 >= 0;
        default: return false;
    }
}

}  // namespace

ages_result schema_open(const void* blob, uint64_t size, SchemaView* out)
{
    ages_result r = anim::asset_check(blob, size, AGES_ASSET_MM_SCHEMA, kSchemaBlobVersion);
    if (r != AGES_OK) return r;
    const SchemaHead* h = asset_array<SchemaHead>(blob, size, sizeof(ages_asset_header), 1);
    if (!h) return AGES_ERR_CORRUPT_DATA;
    if (!(h->sample_rate >= 1.0f && h->sample_rate <= 240.0f) || h->preprocessor < AGES_MM_PREPROCESS_NONE ||
        h->preprocessor > AGES_MM_PREPROCESS_NORMALIZE || h->bone_count == 0 ||
        h->bone_count > AGES_ANIM_MAX_BONES || h->dims == 0 || h->dims > kMaxDims || h->channel_count == 0 ||
        h->channel_count > kMaxChannels)
        return AGES_ERR_CORRUPT_DATA;
    SchemaView v;
    v.content_hash = static_cast<const ages_asset_header*>(blob)->content_hash;
    v.head = h;
    v.channels = asset_array<Channel>(blob, size, h->channels, h->channel_count);
    v.mirror = asset_array<int32_t>(blob, size, h->mirror, h->bone_count);
    v.ref_rotations = asset_array<ages_quat>(blob, size, h->ref_rotations, h->bone_count);
    if (!v.channels || !v.mirror || !v.ref_rotations) return AGES_ERR_CORRUPT_DATA;
    uint32_t dims = 0;
    for (uint32_t i = 0; i < h->channel_count; ++i) {
        const Channel& c = v.channels[i];
        if (!channel_ok(c, h->bone_count) || c.data_offset != dims || c.cardinality > h->dims - dims)
            return AGES_ERR_CORRUPT_DATA;
        dims += c.cardinality;
    }
    if (dims != h->dims) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->bone_count; ++i) {
        const int32_t p = v.mirror[i];
        if (p < 0 || uint32_t(p) >= h->bone_count || v.mirror[p] != int32_t(i)) return AGES_ERR_CORRUPT_DATA;
    }
    *out = v;
    return AGES_OK;
}

ages_result database_open(const void* blob, uint64_t size, DatabaseView* out)
{
    ages_result r = anim::asset_check(blob, size, AGES_ASSET_MM_DATABASE, kDatabaseBlobVersion);
    if (r != AGES_OK) return r;
    const DatabaseHead* h = asset_array<DatabaseHead>(blob, size, sizeof(ages_asset_header), 1);
    if (!h) return AGES_ERR_CORRUPT_DATA;
    if (h->entry_count == 0 || h->entry_count > kMaxEntries || h->range_count == 0 ||
        h->range_count > h->pose_count || h->pose_count > kMaxPoses || h->dims == 0 || h->dims > kMaxDims ||
        h->search_mode < AGES_MM_SEARCH_BRUTE_FORCE || h->search_mode > AGES_MM_SEARCH_VPTREE)
        return AGES_ERR_CORRUPT_DATA;
    if (!finite(h->continuing_pose_cost_bias) || !finite(h->base_cost_bias) || !finite(h->looping_cost_bias))
        return AGES_ERR_CORRUPT_DATA;

    DatabaseView v;
    v.content_hash = static_cast<const ages_asset_header*>(blob)->content_hash;
    v.head = h;
    const uint64_t cells = uint64_t(h->pose_count) * h->dims;
    v.entries = asset_array<DatabaseEntry>(blob, size, h->entries, h->entry_count);
    v.ranges = asset_array<Range>(blob, size, h->ranges, h->range_count);
    v.values = asset_array<float>(blob, size, h->values, cells);
    v.weights_sqrt = asset_array<float>(blob, size, h->weights_sqrt, h->dims);
    v.meta = asset_array<PoseMeta>(blob, size, h->meta, h->pose_count);
    if (!v.entries || !v.ranges || !v.values || !v.weights_sqrt || !v.meta) return AGES_ERR_CORRUPT_DATA;
    if (!all_finite(v.values, cells) || !all_finite(v.weights_sqrt, h->dims)) return AGES_ERR_CORRUPT_DATA;

    uint32_t poses = 0;
    for (uint32_t i = 0; i < h->range_count; ++i) {
        const Range& range = v.ranges[i];
        if (range.entry >= h->entry_count || range.first_pose != poses || range.pose_count == 0 ||
            range.pose_count > h->pose_count - poses || range.first_sample < 0 ||
            uint64_t(range.first_sample) + range.pose_count > (1u << 30))
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t p = 0; p < range.pose_count; ++p)
            if (v.meta[poses + p].range != i || !finite(v.meta[poses + p].cost_addend))
                return AGES_ERR_CORRUPT_DATA;
        poses += range.pose_count;
    }
    if (poses != h->pose_count) return AGES_ERR_CORRUPT_DATA;

    if (h->search_mode != AGES_MM_SEARCH_BRUTE_FORCE) {
        if (h->query_neighbors == 0 || h->query_neighbors > kMaxNeighbors) return AGES_ERR_CORRUPT_DATA;
    }
    if (h->search_mode == AGES_MM_SEARCH_PCA_KDTREE) {
        const uint32_t n = h->kd_point_count, k = h->pca_components;
        if (k == 0 || k > kMaxPcaComponents || k > h->dims || n > h->pose_count) return AGES_ERR_CORRUPT_DATA;
        v.pca_mean = asset_array<float>(blob, size, h->pca_mean, h->dims);
        v.pca_projection = asset_array<float>(blob, size, h->pca_projection, uint64_t(k) * h->dims);
        v.pca_values = asset_array<float>(blob, size, h->pca_values, uint64_t(n) * k);
        v.kd_nodes = asset_array<KdNode>(blob, size, h->kd_nodes, h->kd_node_count);
        v.kd_order = asset_array<uint32_t>(blob, size, h->kd_order, n);
        v.kd_pose = asset_array<uint32_t>(blob, size, h->kd_pose, n);
        if (!v.pca_mean || !v.pca_projection || !v.pca_values || !v.kd_nodes || !v.kd_order || !v.kd_pose)
            return AGES_ERR_CORRUPT_DATA;
        if (n && !kd_valid(v.kd_nodes, h->kd_node_count, v.kd_order, n, k)) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t i = 0; i < n; ++i)
            if (v.kd_pose[i] >= h->pose_count) return AGES_ERR_CORRUPT_DATA;
    }
    if (h->search_mode == AGES_MM_SEARCH_VPTREE) {
        v.vp_nodes = asset_array<VpNode>(blob, size, h->vp_nodes, h->vp_node_count);
        if (!v.vp_nodes || h->vp_node_count > h->pose_count) return AGES_ERR_CORRUPT_DATA;
    }
    *out = v;
    return AGES_OK;
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
