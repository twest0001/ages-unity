// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hot-swap and save-game state. Chunks:
//   "CFG " configuration                                    (required)
//   "LITE" light handles, descriptions, mobility
//   "VIEW" view handles and descriptions
//   "CAST" caster handles, descriptions, static/dynamic     (required)
//   "PEND" queued invalidations and what the GPU holds
//   "ENTR" cache entries with their keys, ids and maps      (required)
//   "FRAM" frame counter, GPU data, resources, feedback     (required)
// Records are written field by field or from structs without implicit padding,
// so saving a loaded state reproduces the blob byte for byte.
#include <string.h>

#include "src/vsm_context.h"

#ifdef AGES_VSM_TEST_STATE_SCHEMA  // test-only image, see vsm_plugin.cpp
#define VSM_STATE_SCHEMA AGES_VSM_TEST_STATE_SCHEMA
#else
#define VSM_STATE_SCHEMA AGES_VSM_STATE_SCHEMA
#endif

namespace ages {
namespace vsm {

namespace {

constexpr uint32_t kTagConfig = AGES_FOURCC('C', 'F', 'G', ' ');
constexpr uint32_t kTagLights = AGES_FOURCC('L', 'I', 'T', 'E');
constexpr uint32_t kTagViews = AGES_FOURCC('V', 'I', 'E', 'W');
constexpr uint32_t kTagCasters = AGES_FOURCC('C', 'A', 'S', 'T');
constexpr uint32_t kTagPending = AGES_FOURCC('P', 'E', 'N', 'D');
constexpr uint32_t kTagEntries = AGES_FOURCC('E', 'N', 'T', 'R');
constexpr uint32_t kTagFrame = AGES_FOURCC('F', 'R', 'A', 'M');
constexpr uint32_t kChunkVersion = 1;
constexpr double kMaxPageSpace = 4503599627370496.0;  // 2^52

struct LightRecord {
    ages_vsm_light_desc desc;
    uint32_t first_active_frame;
    float mobility;
    uint32_t active;
    uint32_t _pad;
};
static_assert(sizeof(LightRecord) == 96, "no padding");

struct CasterRecord {
    ages_vsm_caster_desc desc;
    uint32_t dynamic;
    uint32_t last_invalidated;
};
static_assert(sizeof(CasterRecord) == 64, "no padding");

struct PendingRecord {
    double gpu_center[3];
    float gpu_radius;
    uint32_t gpu_first;
    uint32_t gpu_count;
    uint32_t gpu_known;
    uint32_t gpu_casts;
    uint32_t pending;
};
static_assert(sizeof(PendingRecord) == 48, "no padding");

struct EntryRecord {
    uint64_t light;
    uint64_t view;
    double key_position[3];
    double origin[3];
    double radius;
    float key_direction[3];
    int32_t key_first_level;
    int32_t type;
    uint32_t map_count;
    uint32_t key_distant;
    int32_t rendered_frame;
    int32_t scheduled_frame;
    uint32_t uncached;
    uint32_t receiver_mask;
    uint32_t last_referenced_frame;
    int32_t vsm_id;
    int32_t prev_vsm_id;
};
static_assert(sizeof(EntryRecord) == 128, "no padding");

struct MapRecord {
    double view_center_z;
    double view_radius_z;
    int64_t page_space_x;
    int64_t page_space_y;
    double wpo_threshold_sq;
    double hzb_tw_to_clip[16];
    double hzb_pre_view_translation[3];
    uint32_t hzb_valid;
    uint32_t _pad;
    ProjectionRecord record;
};
static_assert(sizeof(MapRecord) == 40 + 128 + 32 + AGES_VSM_PROJECTION_RECORD_SIZE, "no padding");

struct FrameRecord {
    uint32_t frame_number;
    uint32_t has_prev_data;
    uint32_t drop_all;
    uint32_t frame_open;
    uint32_t generation;
    uint32_t reported_generation;
    uint32_t resource_flags;
    uint32_t needs_full_maps;
    uint32_t needs_directional_maps;
    uint32_t needs_caster_slots;
    float bias;
    uint32_t last_over_frame;
    uint32_t last_feedback_frame;
    int32_t last_free_pages;
    uint32_t last_overflow_flags;
    uint32_t _pad;
    uint32_t last_stats[AGES_VSM_STAT_WORDS];
};
static_assert(sizeof(FrameRecord) == 64 + 4 * AGES_VSM_STAT_WORDS, "no padding");

/* ---- save ----------------------------------------------------------------- */

void save_entries(const ages_plugin_ctx* ctx, BlobWriter& w)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < ctx->entries.size(); ++i)
        if (!ctx->entries[i]->dead) ++count;
    w.put(count);
    for (uint32_t i = 0; i < ctx->entries.size(); ++i) {
        const CacheEntry* e = ctx->entries[i];
        if (e->dead) continue;
        EntryRecord r;
        memset(&r, 0, sizeof r);
        r.light = e->light;
        r.view = e->view;
        memcpy(r.key_position, e->key_position, sizeof r.key_position);
        memcpy(r.origin, e->origin, sizeof r.origin);
        r.radius = e->radius;
        memcpy(r.key_direction, e->key_direction, sizeof r.key_direction);
        r.key_first_level = e->key_first_level;
        r.type = e->type;
        r.map_count = e->map_count;
        r.key_distant = e->key_distant;
        r.rendered_frame = e->rendered_frame;
        r.scheduled_frame = e->scheduled_frame;
        r.uncached = e->uncached;
        r.receiver_mask = e->receiver_mask;
        r.last_referenced_frame = e->last_referenced_frame;
        r.vsm_id = e->vsm_id;
        r.prev_vsm_id = e->prev_vsm_id;
        w.put(r);
        for (uint32_t m = 0; m < e->map_count; ++m) {
            const CacheMap& map = e->maps()[m];
            MapRecord mr;
            memset(&mr, 0, sizeof mr);
            mr.view_center_z = map.view_center_z;
            mr.view_radius_z = map.view_radius_z;
            mr.page_space_x = map.page_space_x;
            mr.page_space_y = map.page_space_y;
            mr.wpo_threshold_sq = map.wpo_threshold_sq;
            memcpy(mr.hzb_tw_to_clip, map.hzb_current.tw_to_clip.m, sizeof mr.hzb_tw_to_clip);
            mr.hzb_pre_view_translation[0] = map.hzb_current.pre_view_translation.x;
            mr.hzb_pre_view_translation[1] = map.hzb_current.pre_view_translation.y;
            mr.hzb_pre_view_translation[2] = map.hzb_current.pre_view_translation.z;
            mr.hzb_valid = map.hzb_current.valid;
            mr.record = map.record;
            w.put(mr);
        }
    }
}

/* ---- load ----------------------------------------------------------------- */

#define AGES_TRY(x)                         \
    do {                                    \
        const ages_result try_r = (x);      \
        if (try_r != AGES_OK) return try_r; \
    } while (0)
#define AGES_REQUIRE(cond)                    \
    do {                                      \
        if (!(cond)) return AGES_ERR_CORRUPT_DATA; \
    } while (0)

bool bounded(double v, double limit) { return v >= -limit && v <= limit; }  // false for NaN
bool bounded3(const double* v, double limit) { return bounded(v[0], limit) && bounded(v[1], limit) && bounded(v[2], limit); }

// Positions the reader at the one chunk with this tag. found = false if absent.
ages_result find_chunk(BlobReader& r, uint32_t tag, bool required, bool* found)
{
    ages_state_chunk c;
    uint32_t matches = 0;
    r.rewind();
    while (r.next_chunk(&c))
        if (c.tag == tag) ++matches;
    *found = matches != 0;
    if (matches > 1 || (required && !matches)) return AGES_ERR_CORRUPT_DATA;
    if (!matches) return AGES_OK;
    r.rewind();
    while (r.next_chunk(&c))
        if (c.tag == tag) break;
    return c.version == kChunkVersion ? AGES_OK : AGES_ERR_VERSION;
}

ages_result load_lights(ages_plugin_ctx* ctx, BlobReader& r)
{
    AGES_TRY(ctx->light_pool.load(r));
    if (!ctx->lights.resize(ctx->light_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->light_pool.size(); ++i) {
        LightRecord rec;
        AGES_TRY(r.get(&rec));
        AGES_REQUIRE(valid_light_desc(rec.desc) && rec.mobility >= 0.0f && rec.mobility <= 1.0f && rec.active <= 1);
        Light& l = ctx->lights[ctx->light_pool.index_at(i)];
        l.desc = rec.desc;
        l.first_active_frame = rec.first_active_frame;
        l.mobility = rec.mobility;
        l.active = rec.active;
    }
    return AGES_OK;
}

ages_result load_views(ages_plugin_ctx* ctx, BlobReader& r)
{
    AGES_TRY(ctx->view_pool.load(r));
    if (!ctx->views.resize(ctx->view_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->view_pool.size(); ++i) {
        View& v = ctx->views[ctx->view_pool.index_at(i)];
        AGES_TRY(r.get(&v.desc));
        AGES_REQUIRE(valid_view_desc(v.desc));
    }
    return AGES_OK;
}

ages_result load_casters(ages_plugin_ctx* ctx, BlobReader& r)
{
    AGES_TRY(ctx->caster_pool.load(r));
    if (!ctx->casters.resize(ctx->caster_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
        CasterRecord rec;
        AGES_TRY(r.get(&rec));
        AGES_REQUIRE(valid_caster_desc(rec.desc) && rec.dynamic <= 1);
        Caster& c = ctx->casters[ctx->caster_pool.index_at(i)];
        c.desc = rec.desc;
        c.dynamic = rec.dynamic;
        c.last_invalidated = rec.last_invalidated;
        c.pending = kPendNew;  // unless PEND says otherwise
    }
    return AGES_OK;
}

ages_result load_pending(ages_plugin_ctx* ctx, BlobReader& r)
{
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
        PendingRecord rec;
        AGES_TRY(r.get(&rec));
        AGES_REQUIRE(bounded3(rec.gpu_center, kMaxCoordinate) && rec.gpu_radius >= 0.0f && rec.gpu_radius <= 1e12f &&
                     rec.gpu_count <= kMaxCasterInstances && rec.gpu_first <= 0xFFFFFFFFu - rec.gpu_count &&
                     rec.gpu_known <= 1 && rec.gpu_casts <= 1 && !(rec.pending & ~kPendAll));
        Caster& c = ctx->casters[ctx->caster_pool.index_at(i)];
        memcpy(c.gpu_center, rec.gpu_center, sizeof c.gpu_center);
        c.gpu_radius = rec.gpu_radius;
        c.gpu_first = rec.gpu_first;
        c.gpu_count = rec.gpu_count;
        c.gpu_known = rec.gpu_known;
        c.gpu_casts = rec.gpu_casts;
        c.pending = rec.pending;
    }
    return AGES_OK;
}

ages_result load_entries(ages_plugin_ctx* ctx, BlobReader& r)
{
    uint32_t count = 0;
    AGES_TRY(r.get(&count));
    AGES_REQUIRE(uint64_t(count) * sizeof(EntryRecord) <= r.remaining());
    const int64_t id_end = int64_t(AGES_VSM_MAX_SINGLE_PAGE_MAPS) + pool_layout(ctx->config).max_full_maps;
    uint64_t last_light = 0, last_view = 0;
    for (uint32_t i = 0; i < count; ++i) {
        EntryRecord rec;
        AGES_TRY(r.get(&rec));
        AGES_REQUIRE(ctx->light_pool.valid(rec.light));
        AGES_REQUIRE(i == 0 || rec.light > last_light || (rec.light == last_light && rec.view > last_view));
        last_light = rec.light;
        last_view = rec.view;
        const Light& l = ctx->lights[HandlePool::index(rec.light)];
        const bool directional = rec.type == AGES_VSM_LIGHT_DIRECTIONAL;
        AGES_REQUIRE(rec.type == l.desc.type);
        AGES_REQUIRE(directional ? ctx->view_pool.valid(rec.view) : rec.view == 0);
        AGES_REQUIRE(directional ? rec.map_count >= 1 && rec.map_count <= kMaxMapsPerEntry
                                 : rec.map_count == (rec.type == AGES_VSM_LIGHT_POINT ? 6u : 1u));
        AGES_REQUIRE(rec.vsm_id >= -1 && rec.vsm_id + int64_t(rec.map_count) <= id_end);
        AGES_REQUIRE(rec.prev_vsm_id >= -1 && rec.prev_vsm_id + int64_t(rec.map_count) <= id_end);
        AGES_REQUIRE(rec.uncached <= 1 && rec.receiver_mask <= 1 && rec.key_distant <= 1);
        AGES_REQUIRE(bounded3(rec.key_position, kMaxCoordinate) && bounded3(rec.origin, kMaxCoordinate) &&
                     bounded(rec.radius, 1e12) && bounded(rec.key_direction[0], 2.0) &&
                     bounded(rec.key_direction[1], 2.0) && bounded(rec.key_direction[2], 2.0));
        CacheEntry* e = ctx->entries.find_or_create(rec.light, rec.view, rec.type, rec.map_count);
        if (!e) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(e->key_position, rec.key_position, sizeof e->key_position);
        memcpy(e->origin, rec.origin, sizeof e->origin);
        e->radius = rec.radius;
        memcpy(e->key_direction, rec.key_direction, sizeof e->key_direction);
        e->key_first_level = rec.key_first_level;
        e->key_distant = rec.key_distant;
        e->rendered_frame = rec.rendered_frame;
        e->scheduled_frame = rec.scheduled_frame;
        e->uncached = rec.uncached;
        e->receiver_mask = rec.receiver_mask;
        e->last_referenced_frame = rec.last_referenced_frame;
        e->vsm_id = rec.vsm_id;
        e->prev_vsm_id = rec.prev_vsm_id;
        for (uint32_t m = 0; m < e->map_count; ++m) {
            MapRecord mr;
            AGES_TRY(r.get(&mr));
            AGES_REQUIRE(bounded(mr.view_center_z, 1e18) && bounded(mr.view_radius_z, 1e18) &&
                         bounded(static_cast<double>(mr.page_space_x), kMaxPageSpace) &&
                         bounded(static_cast<double>(mr.page_space_y), kMaxPageSpace) && mr.hzb_valid <= 1 &&
                         bounded3(mr.hzb_pre_view_translation, 1e18));
            CacheMap& map = e->maps()[m];
            map.view_center_z = mr.view_center_z;
            map.view_radius_z = mr.view_radius_z;
            map.page_space_x = mr.page_space_x;
            map.page_space_y = mr.page_space_y;
            map.wpo_threshold_sq = mr.wpo_threshold_sq;
            memcpy(map.hzb_current.tw_to_clip.m, mr.hzb_tw_to_clip, sizeof mr.hzb_tw_to_clip);
            map.hzb_current.pre_view_translation = d3(mr.hzb_pre_view_translation);
            map.hzb_current.valid = mr.hzb_valid;
            map.record = mr.record;
        }
    }
    return AGES_OK;
}

ages_result load_frame(ages_plugin_ctx* ctx, BlobReader& r)
{
    FrameRecord f;
    AGES_TRY(r.get(&f));
    const uint32_t max_full = pool_layout(ctx->config).max_full_maps;
    AGES_REQUIRE(f.has_prev_data <= 1 && f.drop_all <= 1 && f.frame_open <= 1 && f.generation >= 1 &&
                 f.needs_full_maps <= max_full && f.needs_directional_maps <= max_full &&
                 f.needs_caster_slots <= kMaxCasters && f.bias >= 0.0f && f.bias <= 16.0f &&
                 !(f.resource_flags & ~AGES_VSM_RES_DROP_GPU_CACHE));
    ctx->frame_number = f.frame_number;
    ctx->has_prev_data = f.has_prev_data;
    // A frame that was open when saved never finished on the GPU.
    ctx->drop_all = f.drop_all | f.frame_open;
    ctx->needs = ResourceNeeds{f.needs_full_maps, f.needs_directional_maps, f.needs_caster_slots};
    ctx->reported_generation = f.reported_generation;
    memset(&ctx->resources, 0, sizeof ctx->resources);
    describe_resources(ctx->config, ctx->needs, &ctx->resources);
    ctx->resources.size = sizeof ctx->resources;
    ctx->resources.version = AGES_VSM_RESOURCE_DESC_VERSION;
    ctx->resources.generation = f.generation;
    ctx->resources.flags = f.resource_flags;
    ctx->dynres = DynamicResolution{f.bias, f.last_over_frame};
    ctx->last_feedback_frame = f.last_feedback_frame;
    ctx->last_free_pages = f.last_free_pages;
    ctx->last_overflow_flags = f.last_overflow_flags;
    memcpy(ctx->last_stats, f.last_stats, sizeof ctx->last_stats);
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    BlobReader r;
    AGES_TRY(r.open(blob, size, AGES_VSM_NAME));
    if (r.schema() != VSM_STATE_SCHEMA) return AGES_ERR_VERSION;

    ages_state_chunk c;
    while (r.next_chunk(&c)) {
        const bool known = c.tag == kTagConfig || c.tag == kTagLights || c.tag == kTagViews || c.tag == kTagCasters ||
                           c.tag == kTagPending || c.tag == kTagEntries || c.tag == kTagFrame;
        if (!known && (c.flags & AGES_CHUNK_REQUIRED)) return AGES_ERR_VERSION;
    }

    bool found = false;
    AGES_TRY(find_chunk(r, kTagConfig, true, &found));
    ages_vsm_config config;
    AGES_TRY(r.get(&config));
    AGES_REQUIRE(valid_config(config));
    ctx->config = config;
    AGES_TRY(find_chunk(r, kTagLights, false, &found));
    if (found) AGES_TRY(load_lights(ctx, r));
    AGES_TRY(find_chunk(r, kTagViews, false, &found));
    if (found) AGES_TRY(load_views(ctx, r));
    AGES_TRY(find_chunk(r, kTagCasters, true, &found));
    AGES_TRY(load_casters(ctx, r));
    AGES_TRY(find_chunk(r, kTagPending, false, &found));
    if (found) AGES_TRY(load_pending(ctx, r));
    AGES_TRY(find_chunk(r, kTagEntries, true, &found));
    AGES_TRY(load_entries(ctx, r));
    AGES_TRY(find_chunk(r, kTagFrame, true, &found));
    return load_frame(ctx, r);
}

#undef AGES_TRY
#undef AGES_REQUIRE

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, AGES_VSM_NAME, VSM_STATE_SCHEMA);

    w.begin_chunk(kTagConfig, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(ctx->config);
    w.end_chunk();

    w.begin_chunk(kTagLights, kChunkVersion);
    ctx->light_pool.save(w);
    for (uint32_t i = 0; i < ctx->light_pool.size(); ++i) {
        const Light& l = ctx->lights[ctx->light_pool.index_at(i)];
        const LightRecord rec = {l.desc, l.first_active_frame, l.mobility, l.active, 0};
        w.put(rec);
    }
    w.end_chunk();

    w.begin_chunk(kTagViews, kChunkVersion);
    ctx->view_pool.save(w);
    for (uint32_t i = 0; i < ctx->view_pool.size(); ++i) w.put(ctx->views[ctx->view_pool.index_at(i)].desc);
    w.end_chunk();

    w.begin_chunk(kTagCasters, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->caster_pool.save(w);
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
        const Caster& c = ctx->casters[ctx->caster_pool.index_at(i)];
        const CasterRecord rec = {c.desc, c.dynamic, c.last_invalidated};
        w.put(rec);
    }
    w.end_chunk();

    w.begin_chunk(kTagPending, kChunkVersion);
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
        const Caster& c = ctx->casters[ctx->caster_pool.index_at(i)];
        PendingRecord rec;
        memset(&rec, 0, sizeof rec);
        memcpy(rec.gpu_center, c.gpu_center, sizeof rec.gpu_center);
        rec.gpu_radius = c.gpu_radius;
        rec.gpu_first = c.gpu_first;
        rec.gpu_count = c.gpu_count;
        rec.gpu_known = c.gpu_known;
        rec.gpu_casts = c.gpu_casts;
        rec.pending = c.pending;
        w.put(rec);
    }
    w.end_chunk();

    w.begin_chunk(kTagEntries, kChunkVersion, AGES_CHUNK_REQUIRED);
    save_entries(ctx, w);
    w.end_chunk();

    w.begin_chunk(kTagFrame, kChunkVersion, AGES_CHUNK_REQUIRED);
    FrameRecord f;
    memset(&f, 0, sizeof f);
    f.frame_number = ctx->frame_number;
    f.has_prev_data = ctx->has_prev_data;
    f.drop_all = ctx->drop_all;
    f.frame_open = ctx->stage != kIdle;
    f.generation = ctx->resources.generation;
    f.reported_generation = ctx->reported_generation;
    f.resource_flags = ctx->resources.flags;
    f.needs_full_maps = ctx->needs.full_maps;
    f.needs_directional_maps = ctx->needs.directional_maps;
    f.needs_caster_slots = ctx->needs.caster_slots;
    f.bias = ctx->dynres.bias;
    f.last_over_frame = ctx->dynres.last_over_frame;
    f.last_feedback_frame = ctx->last_feedback_frame;
    f.last_free_pages = ctx->last_free_pages;
    f.last_overflow_flags = ctx->last_overflow_flags;
    memcpy(f.last_stats, ctx->last_stats, sizeof f.last_stats);
    w.put(f);
    w.end_chunk();

    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->stage != kIdle || ctx->light_pool.slot_count() || ctx->view_pool.slot_count() ||
        ctx->caster_pool.slot_count() || ctx->entries.size())
        return AGES_ERR_STATE;
    const ages_result r = load_all(ctx, blob, blob_size);
    if (r != AGES_OK) reset_state(ctx);
    return r;
}

}  // namespace vsm
}  // namespace ages
