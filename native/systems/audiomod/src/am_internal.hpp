// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The seam between the audiomod tracks (docs/systems/audiomod/tracks/COMMON.md).
// Lead-owned: change it only through the lead.
//
// The plugin context holds one pointer per module. Each module type is defined by
// the track that owns it, in its own header. Track A owns banks and worlds;
// Track B owns motors, tables and analysis.
#ifndef AGES_AM_INTERNAL_HPP
#define AGES_AM_INTERNAL_HPP

#include <stdint.h>

#include "ages/ages_audiomod.h"
#include "ages/core/blob.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace am {

struct Banks;     // A
struct Worlds;    // A
struct Motors;    // B
struct Tables;    // B
struct Analysis;  // B

inline constexpr char kSystemName[] = "audiomod";
inline constexpr uint32_t kChunkWorlds = AGES_FOURCC('A', 'M', 'W', 'D');
inline constexpr uint32_t kChunkMotors = AGES_FOURCC('A', 'M', 'M', 'O');
inline constexpr uint32_t kChunkAnalyzers = AGES_FOURCC('A', 'M', 'A', 'N');

}  // namespace am
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::am::Banks* banks;
    ages::am::Worlds* worlds;
    ages::am::Motors* motors;
    ages::am::Tables* tables;
    ages::am::Analysis* analysis;
};

namespace ages {
namespace am {

/* Piecewise linear curve through keys sorted by time; clamped at both ends;
 * 0 for an empty curve. Used by patch transforms (A) and motor curves (B). */
inline float curve_eval(const ages_am_curve_key* keys, uint32_t count, float x)
{
    if (!keys || count == 0) return 0.0f;
    if (!(x > keys[0].time)) return keys[0].value;
    for (uint32_t i = 1; i < count; ++i) {
        if (x < keys[i].time) {
            const ages_am_curve_key& a = keys[i - 1];
            const ages_am_curve_key& b = keys[i];
            const float span = b.time - a.time;
            return span > 0.0f ? a.value + (b.value - a.value) * ((x - a.time) / span) : b.value;
        }
    }
    return keys[count - 1].value;
}

/* ---- module lifecycle ------------------------------------------------------
 * init allocates ctx->X through ctx->host; shutdown frees it and accepts a null
 * ctx->X. save writes the module's chunk(s); load_chunk is called with the
 * reader positioned in a chunk whose tag is the module's, on a freshly
 * initialised module, and validates everything it reads. */

/* Track A: banks and worlds. */
ages_result mixing_init(ages_plugin_ctx* ctx);
void mixing_shutdown(ages_plugin_ctx* ctx);
ages_result mixing_save(ages_plugin_ctx* ctx, BlobWriter& writer);
ages_result mixing_load_chunk(ages_plugin_ctx* ctx, BlobReader& reader, const ages_state_chunk& chunk);

/* Track B. */
ages_result motors_init(ages_plugin_ctx* ctx);
void motors_shutdown(ages_plugin_ctx* ctx);
ages_result motors_save(ages_plugin_ctx* ctx, BlobWriter& writer);
ages_result motors_load_chunk(ages_plugin_ctx* ctx, BlobReader& reader, const ages_state_chunk& chunk);

ages_result tables_init(ages_plugin_ctx* ctx);
void tables_shutdown(ages_plugin_ctx* ctx);

ages_result analysis_init(ages_plugin_ctx* ctx);
void analysis_shutdown(ages_plugin_ctx* ctx);
ages_result analysis_save(ages_plugin_ctx* ctx, BlobWriter& writer);
ages_result analysis_load_chunk(ages_plugin_ctx* ctx, BlobReader& reader, const ages_state_chunk& chunk);

/* The loudest channel level of a METER analyzer's latest result, in [0, 1].
 * False for a bad handle, another kind or no result yet. Called by Track A's
 * follower generator from world_update (MAIN, so safe against analyzer_push). */
bool analyzer_level(const ages_plugin_ctx* ctx, ages_am_analyzer analyzer, float* out_level);

/* ---- Track B's table functions --------------------------------------------
 * Same contracts as the entries of ages_am_api in the public header. */
namespace api {

ages_result AGES_CALL motor_create(ages_plugin_ctx* ctx, const ages_am_motor_desc* desc, ages_am_motor* out_motor);
ages_result AGES_CALL motor_destroy(ages_plugin_ctx* ctx, ages_am_motor motor);
ages_result AGES_CALL motor_reset(ages_plugin_ctx* ctx, ages_am_motor motor);
ages_result AGES_CALL motors_update(ages_plugin_ctx* ctx, const ages_am_motors_packet* packet, uint32_t begin,
                                    uint32_t end);

ages_result AGES_CALL table_register(ages_plugin_ctx* ctx, uint32_t table_id, const float* samples, uint32_t count);
ages_result AGES_CALL table_unregister(ages_plugin_ctx* ctx, uint32_t table_id);
ages_result AGES_CALL table_render(ages_plugin_ctx* ctx, const ages_am_table_render* render);

ages_result AGES_CALL analyzer_create(ages_plugin_ctx* ctx, const ages_am_analyzer_desc* desc,
                                      ages_am_analyzer* out_analyzer);
ages_result AGES_CALL analyzer_destroy(ages_plugin_ctx* ctx, ages_am_analyzer analyzer);
ages_result AGES_CALL analyzer_push(ages_plugin_ctx* ctx, ages_am_analyzer analyzer, const float* interleaved,
                                    uint32_t frames);
ages_result AGES_CALL analyzer_read(ages_plugin_ctx* ctx, ages_am_analyzer analyzer, ages_am_analysis_info* out_info,
                                    float* values, uint32_t capacity);
ages_result AGES_CALL analyze_offline(ages_plugin_ctx* ctx, const ages_am_analyzer_desc* desc, const float* interleaved,
                                      uint64_t frames, float* values, uint64_t capacity,
                                      ages_am_offline_info* out_info);

}  // namespace api
}  // namespace am
}  // namespace ages

#endif
