// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooking and registering motion-matching assets.
#ifndef AGES_MOTION_MM_ASSETS_HPP
#define AGES_MOTION_MM_ASSETS_HPP

#include "ages/epic/ages_motion_defs.h"
#include "context.hpp"
#include "mm_blob.hpp"

namespace ages {
namespace motion {
namespace mm {

ages_result cook_schema(ages_plugin_ctx& ctx, ages_asset_id skeleton, const ages_mm_schema_desc& desc,
                        const ages_writer* out);
ages_result cook_database(ages_plugin_ctx& ctx, const ages_mm_database_desc& desc, const ages_writer* out);
ages_result describe_database(ages_plugin_ctx& ctx, ages_asset_id database, ages_mm_database_info* out);

// Adds the two blob kinds to the context's registry.
bool register_kinds(ages_plugin_ctx& ctx);

// asset_register / asset_unregister: a registered database keeps its schema,
// clips and skeleton registered, and sizes the search scratch.
ages_result register_asset(ages_plugin_ctx& ctx, ages_asset_id id, const void* blob, uint64_t size,
                           uint32_t flags);
ages_result unregister_asset(ages_plugin_ctx& ctx, ages_asset_id id);

// What the hot path needs of a registered database, parsed once.
struct DatabaseRuntime {
    DatabaseView db;
    SchemaView schema;
    Array<anim::ClipView> clips;  // per entry
    uint32_t max_curves = 0;
    bool interpolates = false;  // a channel asks for the interpolated continuing pose
};
// Null if `id` is not a registered database.
const DatabaseRuntime* database_runtime(const ages_plugin_ctx& ctx, ages_asset_id id);

// Views of a registered database and its schema.
bool find_database(const ages_plugin_ctx& ctx, ages_asset_id id, DatabaseView* database, SchemaView* schema);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
