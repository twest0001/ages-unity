// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal data of the gi plugin (docs/systems/gi/DESIGN.md section 4).
//   gi_cards.cpp    cards from mesh triangles
//   epic/src/       card generation and surface-cache allocation (ported)
//   gi_radiance.cpp world-space probe clipmaps
//   gi_view.cpp     per-frame planning and the host copy
//   gi_plugin.cpp   descriptor, handles, scene objects
//   gi_state.cpp    state blob
#ifndef AGES_GI_INTERNAL_HPP
#define AGES_GI_INTERNAL_HPP

#include <string.h>

#include "ages/ages_gi.h"
#include "ages/core/core.hpp"
#include "epic/src/gi_surface_cache.hpp"

namespace ages {
namespace gi {

constexpr uint32_t kMaxScenes = 64;
constexpr uint32_t kMaxViews = 64;
constexpr uint32_t kMaxMeshes = 1u << 16;
constexpr uint32_t kMaxInstances = 1u << 20;

inline bool finite(float v) { return __builtin_isfinite(v); }
inline bool finite(double v) { return __builtin_isfinite(v); }
inline bool finite(ages_vec3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }

// In-place ascending heap sort: deterministic and allocation-free. Callers make
// keys unique by putting an index in the low bits.
void sort_u64(uint64_t* keys, uint32_t count);

// ---- surface-cache atlas -------------------------------------------------------

using Atlas = SurfaceCacheAllocator;  // epic/src/gi_surface_cache.hpp

// ---- radiance cache ------------------------------------------------------------

struct Probe {
    int32_t cell[3];     // in cells of its level
    uint32_t level;
    uint32_t alive;
    uint32_t last_used;    // frame
    uint32_t last_traced;  // frame; 0 = never (or lighting changed)
    uint32_t has_radiance; // first frame it was traced; 0 = none
};

class RadianceCache {
public:
    bool init(Host host, const ages_gi_settings& settings);
    void clear();
    // Move the clipmaps to the camera and drop probes that left them.
    void begin_frame(const double camera[3], uint32_t frame);
    // Ensure the 8 probes around a world position exist and mark them used.
    void request(const double position[3]);
    // Free unused probes, then fill `out` with up to `budget` probes to trace.
    bool schedule(uint32_t budget, Array<uint64_t>& scratch, Array<uint32_t>& out);
    void lighting_changed();

    float cell_size(uint32_t level) const { return cell_size_ * float(1u << level); }
    uint32_t level_count() const { return levels_; }
    uint32_t resolution() const { return res_; }
    uint32_t probe_high_water() const { return high_water_; }
    uint32_t alive() const { return alive_; }
    uint32_t dropped() const { return dropped_; }
    void clipmap(uint32_t level, const double camera[3], ages_gi_gpu_clipmap* out) const;
    void probe(uint32_t index, const double camera[3], ages_gi_gpu_probe* out) const;
    const uint32_t* indirection() const { return table_.data(); }
    uint32_t indirection_count() const { return table_.size(); }

private:
    uint32_t table_index(uint32_t level, const int32_t cell[3]) const;
    bool inside(uint32_t level, const int32_t cell[3]) const;
    void release(uint32_t index);
    void touch(uint32_t level, const int32_t cell[3]);

    Array<Probe> probes_;
    Array<uint32_t> free_;
    Array<uint32_t> table_;  // levels * res^3
    int32_t min_[AGES_GI_MAX_CLIPMAPS][3] = {};
    uint32_t levels_ = 0, res_ = 0, keep_frames_ = 0, frame_ = 0;
    uint32_t high_water_ = 0, alive_ = 0, dropped_ = 0;
    float cell_size_ = 1.0f;
};

// ---- scene objects ---------------------------------------------------------------

struct Mesh {
    uint32_t card_count;
    uint32_t users;
    ages_gi_card cards[AGES_GI_MAX_CARDS_PER_MESH];
};

struct Scene {
    uint32_t instance_count;
    uint32_t view_count;
};

struct Instance {
    uint64_t scene;
    uint64_t mesh;
    ages_transform transform;
    uint32_t flags;
    uint32_t capture_revision;  // rotation or scale changed
    uint32_t light_revision;    // any transform change
    uint32_t _pad;
};

// One card of one instance that has an atlas rectangle in a view.
struct CardEntry {
    uint64_t instance;
    uint32_t local;  // card index in the mesh
    uint32_t used;
    uint32_t x, y, w, h;
    uint32_t wanted_frame;
    uint32_t captured_frame;  // frame of the last capture request; 0 = never
    uint32_t first_captured;  // frame of the first one; 0 = never
    uint32_t capture_revision;
    uint32_t light_revision;
    uint32_t direct_frame;
    uint32_t indirect_frame;
    float distance;
};

// A card the camera wants this frame.
struct Wanted {
    uint64_t instance;
    uint32_t local;
    uint32_t w, h;
    uint32_t entry;  // AGES_GI_INVALID_INDEX until allocated
    float distance;
};

struct View {
    uint64_t scene = 0;
    ages_gi_settings settings = {};
    uint32_t frame = 0;
    uint32_t planned = 0;
    uint32_t reset_flags = AGES_GI_RESET_ATLAS | AGES_GI_RESET_PROBES;
    double camera[3] = {};
    Atlas atlas;
    RadianceCache radiance;
    HashMap64 lookup;  // (instance index << 8 | local card) -> entry
    Array<CardEntry> entries;
    Array<uint32_t> free_entries;
    // The planned frame.
    Array<ages_gi_gpu_card> gpu_cards;
    Array<ages_gi_capture_request> captures;
    Array<uint32_t> direct, indirect, traces;
    // Scratch.
    Array<Wanted> wanted;
    Array<uint64_t> keys;
    ages_gi_view_stats stats = {};
};

}  // namespace gi
}  // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ::ages::HandlePool scenes, meshes, instances, views;
    ::ages::Array<::ages::gi::Scene> scene_data;  // indexed by HandlePool::index
    ::ages::Array<::ages::gi::Mesh> mesh_data;
    ::ages::Array<::ages::gi::Instance> instance_data;
    ::ages::Array<::ages::gi::View*> view_data;   // null for free slots

    explicit ages_plugin_ctx(::ages::Host h) : host(h)
    {
        scenes.init(h, ::ages::gi::kMaxScenes);
        meshes.init(h, ::ages::gi::kMaxMeshes);
        instances.init(h, ::ages::gi::kMaxInstances);
        views.init(h, ::ages::gi::kMaxViews);
        scene_data.init(h);
        mesh_data.init(h);
        instance_data.init(h);
        view_data.init(h);
    }
    ~ages_plugin_ctx() { destroy_views(); }
    void destroy_views()
    {
        for (uint32_t i = 0; i < view_data.size(); ++i) {
            host.destroy(view_data[i]);
            view_data[i] = nullptr;
        }
    }
    void clear_state()
    {
        destroy_views();
        scenes.clear();
        meshes.clear();
        instances.clear();
        views.clear();
        scene_data.clear();
        mesh_data.clear();
        instance_data.clear();
        view_data.clear();
    }
    ::ages::gi::View* view(ages_gi_view h)
    {
        return views.valid(h.id) ? view_data[::ages::HandlePool::index(h.id)] : nullptr;
    }
};

namespace ages {
namespace gi {

// gi_cards.cpp
ages_result AGES_CALL cards_build(ages_plugin_ctx* ctx, const ages_gi_card_build_desc* desc,
                                  const ages_cview* positions, const ages_cview* indices,
                                  const ages_view* out_cards, uint32_t* out_count);

// gi_plugin.cpp
bool card_ok(const ages_gi_card& card);

// gi_view.cpp
void default_settings_for(const ages_space& space, ages_gi_settings* out);
ages_result accept_settings(const ages_gi_settings* in, ages_gi_settings* out);
ages_result create_view(ages_plugin_ctx* ctx, uint64_t scene, const ages_gi_settings& settings, View** out);
ages_result AGES_CALL view_set_settings(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_settings* settings);
ages_result AGES_CALL view_update(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_frame_input* input,
                                  const ages_cview* probe_points, ages_gi_frame_counts* out_counts);
ages_result AGES_CALL view_write(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_frame_buffers* buffers);
ages_result AGES_CALL view_stats(ages_plugin_ctx* ctx, ages_gi_view view, ages_gi_view_stats* out);
ages_result AGES_CALL view_get_settings(ages_plugin_ctx* ctx, ages_gi_view view, ages_gi_settings* out);

// gi_state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace gi
}  // namespace ages

#endif
