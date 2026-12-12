// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooking schemas and databases, and their registration. The feature maths and
// the indexing rules live in ../epic/mm; this file checks the inputs, runs the
// stages and writes the blobs.
#include "mm_assets.hpp"

#include <string.h>

#include "../epic/mm/build/indexer.hpp"
#include "../epic/mm/schema.hpp"
#include "../epic/mm/vptree.hpp"
#include "ages/animcore/asset_blob.hpp"
#include "pca.hpp"

namespace ages {
namespace motion {
namespace mm {

static_assert(sizeof(ages_asset_header) % anim::kAssetAlign == 0, "heads follow the header");

namespace {

using anim::Asset;
using anim::AssetBuilder;

constexpr uint64_t kMaxCells = 1u << 26;  // feature values in one database

float floor_f(float x) { return __builtin_floorf(x); }
float ceil_f(float x) { return __builtin_ceilf(x); }

const Asset* find_kind(const anim::Registry& registry, ages_asset_id id, uint32_t magic)
{
    const Asset* a = registry.find(id);
    return a && a->magic == magic ? a : nullptr;
}

bool open_schema(const anim::Registry& registry, ages_asset_id id, SchemaView* out)
{
    // Registered blobs were validated when they were added.
    const Asset* a = find_kind(registry, id, AGES_ASSET_MM_SCHEMA);
    return a && schema_open(a->blob, a->size, out) == AGES_OK;
}

struct SourceRange {
    Range range;
    anim::ClipView clip;
};

ages_result gather_ranges(const ages_plugin_ctx& ctx, const ages_mm_database_desc& desc, const SchemaView& schema,
                          Array<DatabaseEntry>* entries, Array<SourceRange>* ranges, uint32_t* pose_count)
{
    const float rate = schema.head->sample_rate;
    Array<TimeRange> times(ctx.host, AGES_MEM_TEMP);
    uint32_t poses = 0;
    for (uint32_t i = 0; i < desc.entry_count; ++i) {
        const ages_mm_db_entry& e = desc.entries[i];
        anim::ClipView clip;
        const Asset* asset = find_kind(ctx.registry, e.clip, AGES_ASSET_CLIP);
        if (!asset || !ctx.registry.clip(e.clip, &clip)) return AGES_ERR_NOT_FOUND;
        if (clip.skeleton_hash != schema.head->skeleton_hash || clip.additive()) return AGES_ERR_INVALID_ARG;
        if (e.mirror < AGES_MM_MIRROR_ORIGINAL || e.mirror > AGES_MM_MIRROR_BOTH ||
            !(e.sample_start - e.sample_start == 0.0f) || !(e.sample_end - e.sample_end == 0.0f))
            return AGES_ERR_INVALID_ARG;

        DatabaseEntry out = {};
        out.clip = e.clip;
        out.clip_hash = asset->content_hash;
        out.sample_start = e.sample_start;
        out.sample_end = e.sample_end;
        out.mirror = e.mirror;
        out.flags = e.flags;
        out.tag = e.tag;
        if (!entries->push(out)) return AGES_ERR_OUT_OF_MEMORY;

        const bool looping = (clip.looping() || (e.flags & AGES_MM_ENTRY_LOOP)) && clip.duration > 0.0f &&
                             e.sample_start == 0.0f && e.sample_end == 0.0f;
        const ages_result r = valid_ranges(clip, e, looping, &times);
        if (r != AGES_OK) return r;
        for (uint32_t t = 0; t < times.size(); ++t) {
            const float first = ceil_f(times[t].min * rate - 1.0e-3f);
            const float last = floor_f(times[t].max * rate + 1.0e-3f);
            if (!(first >= 0.0f && last >= first && last < float(kMaxPoses))) continue;
            const uint32_t count = uint32_t(last - first) + 1u;
            for (uint32_t mirrored = 0; mirrored < 2; ++mirrored) {
                if (mirrored ? e.mirror == AGES_MM_MIRROR_ORIGINAL : e.mirror == AGES_MM_MIRROR_MIRRORED)
                    continue;
                if (count > kMaxPoses - poses) return AGES_ERR_INVALID_ARG;
                SourceRange s = {};
                s.range.entry = i;
                s.range.mirrored = mirrored;
                s.range.looping = looping;
                s.range.disable_reselection = (e.flags & AGES_MM_ENTRY_DISABLE_RESELECTION) != 0;
                s.range.first_pose = poses;
                s.range.pose_count = count;
                s.range.first_sample = int32_t(first);
                s.clip = clip;
                if (!ranges->push(s)) return AGES_ERR_OUT_OF_MEMORY;
                poses += count;
            }
        }
    }
    *pose_count = poses;
    return poses ? AGES_OK : AGES_ERR_INVALID_ARG;
}

struct PcaIndex {
    Array<float> mean, projection, values;
    Array<KdNode> nodes;
    Array<uint32_t> order;
};

ages_result build_pca(Host host, const float* values, const float* weights_sqrt, uint32_t dims,
                      const Array<uint32_t>& poses, uint32_t components, uint32_t leaf, PcaIndex* out)
{
    const uint32_t n = poses.size();
    Array<float> weighted(host, AGES_MEM_TEMP);
    if (!weighted.resize(n * dims) || !out->mean.resize(dims) || !out->projection.resize(components * dims) ||
        !out->values.resize(n * components))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t d = 0; d < dims; ++d)
            weighted[i * dims + d] = values[uint64_t(poses[i]) * dims + d] * weights_sqrt[d];
    if (n == 0) return AGES_OK;
    if (!pca_fit(host, weighted.data(), n, dims, components, out->mean.data(), out->projection.data()))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i)
        pca_project(out->mean.data(), out->projection.data(), dims, components, weighted.data() + i * dims,
                    out->values.data() + i * components);
    if (!kd_build(host, out->values.data(), n, components, leaf, &out->nodes, &out->order))
        return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result validate_schema(void*, const anim::Registry&, const void* blob, uint64_t size)
{
    SchemaView v;
    return schema_open(blob, size, &v);
}

ages_result validate_database(void* user, const anim::Registry& registry, const void* blob, uint64_t size)
{
    DatabaseView db;
    const ages_result r = database_open(blob, size, &db);
    if (r != AGES_OK) return r;
    const DatabaseHead& h = *db.head;
    SchemaView schema;
    if (!open_schema(registry, h.schema, &schema) || schema.content_hash != h.schema_hash)
        return AGES_ERR_NOT_FOUND;
    if (schema.head->dims != h.dims || schema.head->skeleton_hash != h.skeleton_hash)
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h.entry_count; ++i) {
        const Asset* clip = find_kind(registry, db.entries[i].clip, AGES_ASSET_CLIP);
        if (!clip || clip->content_hash != db.entries[i].clip_hash) return AGES_ERR_NOT_FOUND;
    }
    if (!registry.find_by_hash(AGES_ASSET_SKELETON, h.skeleton_hash)) return AGES_ERR_NOT_FOUND;
    ages_plugin_ctx& ctx = *static_cast<ages_plugin_ctx*>(user);
    if (h.search_mode == AGES_MM_SEARCH_VPTREE &&
        !vp_valid(ctx.host, db.vp_nodes, h.vp_node_count, h.pose_count))
        return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

// Takes or drops the references a registered database holds.
void reference(anim::Registry& registry, const DatabaseView& db, bool take)
{
    const Asset* skeleton = registry.find_by_hash(AGES_ASSET_SKELETON, db.head->skeleton_hash);
    const ages_asset_id skeleton_id = skeleton ? skeleton->id : 0;
    if (take) {
        registry.add_ref(db.head->schema);
        if (skeleton) registry.add_ref(skeleton_id);
        for (uint32_t i = 0; i < db.head->entry_count; ++i) registry.add_ref(db.entries[i].clip);
    } else {
        registry.release(db.head->schema);
        if (skeleton) registry.release(skeleton_id);
        for (uint32_t i = 0; i < db.head->entry_count; ++i) registry.release(db.entries[i].clip);
    }
}

void detach_runtime(void* user, void* attachment)
{
    static_cast<ages_plugin_ctx*>(user)->host.destroy(static_cast<DatabaseRuntime*>(attachment));
}

bool attach_runtime(ages_plugin_ctx& ctx, ages_asset_id id, const DatabaseView& db, const SchemaView& schema)
{
    DatabaseRuntime* rt = ctx.host.create<DatabaseRuntime>();
    if (!rt) return false;
    rt->db = db;
    rt->schema = schema;
    rt->clips.init(ctx.host, AGES_MEM_ASSET);
    bool ok = rt->clips.resize(db.head->entry_count);
    for (uint32_t i = 0; ok && i < db.head->entry_count; ++i) {
        ok = ctx.registry.clip(db.entries[i].clip, &rt->clips[i]);
        if (ok && rt->clips[i].curve_count > rt->max_curves) rt->max_curves = rt->clips[i].curve_count;
    }
    for (uint32_t i = 0; i < schema.head->channel_count; ++i)
        if (schema.channels[i].input_query_pose == AGES_MM_QUERY_CONTINUING_INTERP) rt->interpolates = true;
    if (ok && ctx.registry.attach(id, rt, detach_runtime, &ctx)) return true;
    ctx.host.destroy(rt);
    return false;
}

}  // namespace

const DatabaseRuntime* database_runtime(const ages_plugin_ctx& ctx, ages_asset_id id)
{
    const Asset* a = find_kind(ctx.registry, id, AGES_ASSET_MM_DATABASE);
    return a ? static_cast<const DatabaseRuntime*>(a->attachment) : nullptr;
}

bool register_kinds(ages_plugin_ctx& ctx)
{
    return ctx.registry.add_kind(AGES_ASSET_MM_SCHEMA, kSchemaBlobVersion, validate_schema, &ctx) &&
           ctx.registry.add_kind(AGES_ASSET_MM_DATABASE, kDatabaseBlobVersion, validate_database, &ctx);
}

ages_result register_asset(ages_plugin_ctx& ctx, ages_asset_id id, const void* blob, uint64_t size,
                           uint32_t flags)
{
    const ages_result r = ctx.registry.add(id, blob, size, flags);
    if (r != AGES_OK) return r;
    DatabaseView db;
    SchemaView schema;
    if (find_database(ctx, id, &db, &schema)) {
        if (!attach_runtime(ctx, id, db, schema)) {
            ctx.registry.remove(id);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        reference(ctx.registry, db, true);
    }
    return AGES_OK;
}

ages_result unregister_asset(ages_plugin_ctx& ctx, ages_asset_id id)
{
    DatabaseView db;
    SchemaView schema;
    const Asset* a = ctx.registry.find(id);
    // The views point into the blob, so the references go before it does.
    if (a && a->ref_count == 0 && find_database(ctx, id, &db, &schema)) reference(ctx.registry, db, false);
    return ctx.registry.remove(id);
}

bool find_database(const ages_plugin_ctx& ctx, ages_asset_id id, DatabaseView* database, SchemaView* schema)
{
    const Asset* a = find_kind(ctx.registry, id, AGES_ASSET_MM_DATABASE);
    return a && database_open(a->blob, a->size, database) == AGES_OK &&
           open_schema(ctx.registry, database->head->schema, schema);
}

ages_result cook_schema(ages_plugin_ctx& ctx, ages_asset_id skeleton_id, const ages_mm_schema_desc& desc,
                        const ages_writer* out)
{
    if (desc.size < sizeof(desc) || desc.version != AGES_MM_SCHEMA_DESC_VERSION) return AGES_ERR_VERSION;
    const float rate = desc.sample_rate == 0.0f ? 30.0f : desc.sample_rate;
    if (!(rate >= 1.0f && rate <= 240.0f) || desc.preprocessor < AGES_MM_PREPROCESS_NONE ||
        desc.preprocessor > AGES_MM_PREPROCESS_NORMALIZE || desc.mirror_axis < AGES_AXIS_RIGHT ||
        desc.mirror_axis > AGES_AXIS_FORWARD)
        return AGES_ERR_INVALID_ARG;
    anim::SkeletonView skeleton;
    if (!ctx.registry.skeleton(skeleton_id, &skeleton)) return AGES_ERR_NOT_FOUND;
    const uint32_t n = skeleton.bone_count;

    Array<Channel> channels(ctx.host, AGES_MEM_TEMP);
    uint32_t dims = 0;
    const ages_result r = flatten_channels(desc, skeleton, ctx.space, &channels, &dims);
    if (r != AGES_OK) return r;

    Array<int32_t> mirror(ctx.host, AGES_MEM_TEMP);
    Array<ages_quat> ref(ctx.host, AGES_MEM_TEMP);
    if (!mirror.resize(n) || !ref.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i) {
        int32_t partner = desc.mirror_bones ? desc.mirror_bones[i] : -1;
        if (partner == -1) partner = int32_t(i);
        if (partner < 0 || partner >= int32_t(n)) return AGES_ERR_INVALID_ARG;
        mirror[i] = partner;
        ref[i] = skeleton.ref_model[i].rot;
    }
    for (uint32_t i = 0; i < n; ++i)
        if (mirror[mirror[i]] != int32_t(i)) return AGES_ERR_INVALID_ARG;

    AssetBuilder b(ctx.host);
    const uint32_t head_at = b.append(nullptr, sizeof(SchemaHead));
    SchemaHead head;
    memset(&head, 0, sizeof(head));
    head.skeleton_hash = skeleton.content_hash;
    head.sample_rate = rate;
    head.preprocessor = desc.preprocessor;
    head.mirror_axis = desc.mirror_axis;
    head.mirror_normal = ctx.space.axis(desc.mirror_axis);
    head.bone_count = n;
    head.dims = dims;
    head.channel_count = channels.size();
    head.channels = b.append_array(channels.data(), channels.size());
    head.mirror = b.append_array(mirror.data(), n);
    head.ref_rotations = b.append_array(ref.data(), n);
    if (!b.ok()) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(b.at(head_at), &head, sizeof(head));
    return b.finish(AGES_ASSET_MM_SCHEMA, kSchemaBlobVersion, out);
}

ages_result cook_database(ages_plugin_ctx& ctx, const ages_mm_database_desc& desc, const ages_writer* out)
{
    if (desc.size < sizeof(desc) || desc.version != AGES_MM_DATABASE_DESC_VERSION) return AGES_ERR_VERSION;
    if (!desc.entries || desc.entry_count == 0 || desc.entry_count > kMaxEntries ||
        desc.search_mode < AGES_MM_SEARCH_BRUTE_FORCE || desc.search_mode > AGES_MM_SEARCH_VPTREE)
        return AGES_ERR_INVALID_ARG;
    const float biases[] = {desc.continuing_pose_cost_bias, desc.base_cost_bias, desc.looping_cost_bias};
    for (float bias : biases)
        if (!(__builtin_fabsf(bias) < 1.0e9f)) return AGES_ERR_INVALID_ARG;

    const Asset* schema_asset = find_kind(ctx.registry, desc.schema, AGES_ASSET_MM_SCHEMA);
    SchemaView schema;
    if (!schema_asset || !open_schema(ctx.registry, desc.schema, &schema)) return AGES_ERR_NOT_FOUND;
    const uint32_t dims = schema.head->dims;
    const Asset* skeleton_asset = ctx.registry.find_by_hash(AGES_ASSET_SKELETON, schema.head->skeleton_hash);
    anim::SkeletonView skeleton;
    if (!skeleton_asset || !ctx.registry.skeleton(skeleton_asset->id, &skeleton)) return AGES_ERR_NOT_FOUND;
    if (skeleton.bone_count != schema.head->bone_count) return AGES_ERR_CORRUPT_DATA;

    Array<DatabaseEntry> entries(ctx.host, AGES_MEM_TEMP);
    Array<SourceRange> sources(ctx.host, AGES_MEM_TEMP);
    uint32_t pose_count = 0;
    ages_result r = gather_ranges(ctx, desc, schema, &entries, &sources, &pose_count);
    if (r != AGES_OK) return r;
    if (uint64_t(pose_count) * dims > kMaxCells) return AGES_ERR_INVALID_ARG;

    Array<float> values(ctx.host, AGES_MEM_TEMP), weights(ctx.host, AGES_MEM_TEMP);
    Array<PoseMeta> meta(ctx.host, AGES_MEM_TEMP);
    Array<Range> ranges(ctx.host, AGES_MEM_TEMP);
    if (!values.resize(pose_count * dims) || !weights.resize(dims) || !meta.resize(pose_count) ||
        !ranges.resize(sources.size()))
        return AGES_ERR_OUT_OF_MEMORY;

    const IndexContext index = {ctx.host, &ctx.space, &skeleton, schema.channels, schema.head->channel_count, dims,
                                schema.head->sample_rate, desc.base_cost_bias, desc.looping_cost_bias};
    const Mirror mirror = {schema.head->mirror_normal, schema.mirror, skeleton.parents, schema.ref_rotations,
                           skeleton.bone_count};
    for (uint32_t i = 0; i < sources.size(); ++i) {
        const Range& range = sources[i].range;
        ranges[i] = range;
        r = index_range(index, sources[i].clip, range.mirrored ? &mirror : nullptr, range,
                        values.data() + uint64_t(range.first_pose) * dims, meta.data() + range.first_pose);
        if (r != AGES_OK) return r;
        for (uint32_t p = 0; p < range.pose_count; ++p) meta[range.first_pose + p].range = i;
    }
    r = preprocess_weights(ctx.host, ctx.space, schema.channels, schema.head->channel_count,
                           schema.head->preprocessor, values.data(), pose_count, dims, weights.data());
    if (r != AGES_OK) return r;

    DatabaseHead head;
    memset(&head, 0, sizeof(head));
    head.schema = desc.schema;
    head.schema_hash = schema.content_hash;
    head.skeleton_hash = schema.head->skeleton_hash;
    head.entry_count = entries.size();
    head.range_count = ranges.size();
    head.pose_count = pose_count;
    head.dims = dims;
    head.search_mode = desc.search_mode;
    head.leaf_size = desc.kdtree_leaf_size ? desc.kdtree_leaf_size : 16u;
    head.query_neighbors = desc.kdtree_query_neighbors ? desc.kdtree_query_neighbors : 200u;
    if (head.query_neighbors > 1024u) head.query_neighbors = 1024u;
    head.continuing_pose_cost_bias = desc.continuing_pose_cost_bias;
    head.base_cost_bias = desc.base_cost_bias;
    head.looping_cost_bias = desc.looping_cost_bias;
    head.min_cost_addend = meta[0].cost_addend;
    for (uint32_t i = 1; i < pose_count; ++i)
        if (meta[i].cost_addend < head.min_cost_addend) head.min_cost_addend = meta[i].cost_addend;

    // Trees leave out the poses no search may enter.
    Array<uint32_t> poses(ctx.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < pose_count; ++i)
        if (!(meta[i].flags & kPoseBlockTransition) && !poses.push(i)) return AGES_ERR_OUT_OF_MEMORY;

    PcaIndex pca;
    pca.mean.init(ctx.host, AGES_MEM_TEMP);
    pca.projection.init(ctx.host, AGES_MEM_TEMP);
    pca.values.init(ctx.host, AGES_MEM_TEMP);
    Array<VpNode> vp(ctx.host, AGES_MEM_TEMP);
    if (desc.search_mode == AGES_MM_SEARCH_PCA_KDTREE) {
        uint32_t components = desc.pca_components ? desc.pca_components : 4u;
        if (components > dims) components = dims;
        if (components > kMaxPcaComponents) components = kMaxPcaComponents;
        head.pca_components = components;
        r = build_pca(ctx.host, values.data(), weights.data(), dims, poses, components, head.leaf_size, &pca);
        if (r != AGES_OK) return r;
        head.kd_point_count = poses.size();
        head.kd_node_count = pca.nodes.size();
    } else if (desc.search_mode == AGES_MM_SEARCH_VPTREE && poses.size()) {
        if (!vp_build(ctx.host, values.data(), weights.data(), dims, poses.data(), poses.size(), &vp))
            return AGES_ERR_OUT_OF_MEMORY;
        head.vp_node_count = vp.size();
    }

    AssetBuilder b(ctx.host);
    const uint32_t head_at = b.append(nullptr, sizeof(DatabaseHead));
    head.entries = b.append_array(entries.data(), entries.size());
    head.ranges = b.append_array(ranges.data(), ranges.size());
    head.values = b.append_array(values.data(), values.size());
    head.weights_sqrt = b.append_array(weights.data(), dims);
    head.meta = b.append_array(meta.data(), pose_count);
    if (desc.search_mode == AGES_MM_SEARCH_PCA_KDTREE) {
        head.pca_mean = b.append_array(pca.mean.data(), pca.mean.size());
        head.pca_projection = b.append_array(pca.projection.data(), pca.projection.size());
        head.pca_values = b.append_array(pca.values.data(), pca.values.size());
        head.kd_nodes = b.append_array(pca.nodes.data(), pca.nodes.size());
        head.kd_order = b.append_array(pca.order.data(), pca.order.size());
        head.kd_pose = b.append_array(poses.data(), poses.size());
    }
    if (desc.search_mode == AGES_MM_SEARCH_VPTREE) head.vp_nodes = b.append_array(vp.data(), vp.size());
    if (!b.ok()) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(b.at(head_at), &head, sizeof(head));
    return b.finish(AGES_ASSET_MM_DATABASE, kDatabaseBlobVersion, out);
}

ages_result describe_database(ages_plugin_ctx& ctx, ages_asset_id database, ages_mm_database_info* out)
{
    if (out->size < sizeof(*out) || out->version != AGES_MM_DATABASE_INFO_VERSION) return AGES_ERR_VERSION;
    DatabaseView db;
    SchemaView schema;
    if (!find_database(ctx, database, &db, &schema)) return AGES_ERR_NOT_FOUND;
    out->schema_hash = db.head->schema_hash;
    out->pose_count = db.head->pose_count;
    out->feature_dims = db.head->dims;
    out->entry_count = db.head->entry_count;
    out->search_mode = db.head->search_mode;
    out->index_bytes = find_kind(ctx.registry, database, AGES_ASSET_MM_DATABASE)->size;
    return AGES_OK;
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
