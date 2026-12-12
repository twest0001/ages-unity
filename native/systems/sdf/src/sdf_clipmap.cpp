// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Global distance field clipmaps: world-anchored, wraparound page tables, dirty
// pages and the CPU decision of which pages exist (UE decides on the GPU).
// Page (x, y, z) of the world covers [x, x + 1) * page size; its slot in the
// table is the coordinate modulo the pages per edge.
#include <string.h>

#include "sdf_core.hpp"
#include "sdf_view.hpp"

namespace ages::sdf {
namespace {

int32_t mod(int32_t v, int32_t n)
{
    const int32_t m = v % n;
    return m < 0 ? m + n : m;
}

int32_t floor_to_int(float v)
{
    const float f = __builtin_floorf(v);
    return f < -1.0e9f ? -1000000000 : f > 1.0e9f ? 1000000000 : int32_t(f);
}

float page_size(const View& v, uint32_t clipmap)
{
    return 2.0f * clipmap_half_extent(v, clipmap) / float(v.resolution) * float(AGES_SDF_UNIQUE_PAGE_SIZE);
}

uint32_t pages_per_clipmap(const View& v)
{
    return v.pages_per_edge * v.pages_per_edge * v.pages_per_edge;
}

void set_entry(View& v, Plan& plan, uint32_t entry, uint32_t value)
{
    if (v.table[entry] == value) return;
    v.table[entry] = value;
    plan.table.push(ages_sdf_word_write{entry, value});  // reserved by the caller
}

uint32_t alloc_page(View& v)
{
    if (v.free_pages.empty()) {
        ++v.failed_pages;
        return AGES_SDF_INVALID_PAGE;
    }
    const uint32_t page = v.free_pages.back();
    v.free_pages.pop();
    return page;
}

}  // namespace

float clipmap_half_extent(const View& v, uint32_t clipmap)
{
    return ages_sdf_epic_clipmap_half_extent(v.desc.view_distance, v.desc.distance_exponent,
                                             v.desc.clipmap_count ? v.desc.clipmap_count : 4u, clipmap);
}

bool clipmap_init(View& v)
{
    const uint32_t pages = v.desc.clipmap_count * pages_per_clipmap(v);
    if (!v.dirty.resize(pages) || !v.table.resize(pages * v.layers) || !v.free_pages.reserve(v.max_pages)) return false;
    clipmap_reset(v);
    return true;
}

void clipmap_reset(View& v)
{
    for (uint32_t i = 0; i < v.table.size(); ++i) v.table[i] = AGES_SDF_INVALID_PAGE;
    for (uint32_t i = 0; i < v.dirty.size(); ++i) v.dirty[i] = 0;
    v.free_pages.clear();
    for (uint32_t i = 0; i < v.max_pages; ++i) v.free_pages.push(v.max_pages - 1u - i);  // reserved
    for (Clipmap& c : v.clipmaps) c = Clipmap{};
    v.write_whole_table = 1;
}

void clipmap_mark(View& v, const Box& box)
{
    const int32_t n = int32_t(v.pages_per_edge);
    for (uint32_t c = 0; c < v.desc.clipmap_count; ++c) {
        if (!v.clipmaps[c].valid) continue;  // everything is marked when it first updates
        const float size = page_size(v, c);
        const float influence = float(AGES_SDF_INFLUENCE_VOXELS) * size / float(AGES_SDF_UNIQUE_PAGE_SIZE);
        int32_t first[3], last[3];
        for (int a = 0; a < 3; ++a) {
            const int32_t lo = v.clipmaps[c].center[a] - n / 2;
            first[a] = floor_to_int((box.min[a] - influence) / size);
            last[a] = floor_to_int((box.max[a] + influence) / size);
            if (first[a] < lo) first[a] = lo;
            if (last[a] > lo + n - 1) last[a] = lo + n - 1;
        }
        uint8_t* dirty = v.dirty.data() + c * pages_per_clipmap(v);
        for (int32_t z = first[2]; z <= last[2]; ++z)
            for (int32_t y = first[1]; y <= last[1]; ++y)
                for (int32_t x = first[0]; x <= last[0]; ++x)
                    dirty[mod(x, n) + n * (mod(y, n) + n * mod(z, n))] |= box.is_static ? 3u : 2u;
    }
}

bool clipmap_plan(View& v, Host host, const Scene& s, const float camera[3], bool full,
                  const Array<uint32_t>& object_of_slot, Plan& plan)
{
    const int32_t n = int32_t(v.pages_per_edge);
    const uint32_t per_clipmap = pages_per_clipmap(v);
    Array<uint32_t> found(host, AGES_MEM_TEMP), list(host, AGES_MEM_TEMP);
    Array<ages_sdf_page_job> full_jobs(host, AGES_MEM_TEMP);  // after every static job
    if (!plan.table.reserve(v.table.size())) return false;

    for (uint32_t c = 0; c < v.desc.clipmap_count; ++c) {
        Clipmap& clip = v.clipmaps[c];
        uint32_t frequency = 1, phase = 0;
        ages_sdf_epic_update_frequency(c, v.desc.clipmap_count, v.desc.updates_per_frame, &frequency, &phase);
        if (!full && clip.valid && v.frame_index % frequency != phase) continue;

        const float size = page_size(v, c);
        const float voxel = size / float(AGES_SDF_UNIQUE_PAGE_SIZE);
        const float influence = float(AGES_SDF_INFLUENCE_VOXELS) * voxel;
        const float reach = influence + 0.8660254f * size;  // to any voxel of the page
        const float min_radius = ages_sdf_epic_min_object_radius(voxel, host.space().meters_per_unit);

        int32_t center[3], old_lo[3], lo[3];
        for (int a = 0; a < 3; ++a) {
            center[a] = floor_to_int(camera[a] / size + 0.5f);
            old_lo[a] = clip.center[a] - n / 2;
            lo[a] = center[a] - n / 2;
        }
        uint8_t* dirty = v.dirty.data() + c * per_clipmap;
        for (int32_t i = 0; i < int32_t(per_clipmap); ++i) {
            const int32_t slot[3] = {i % n, i / n % n, i / (n * n)};
            bool changed = !clip.valid || full;
            for (int a = 0; a < 3 && !changed; ++a)
                changed = old_lo[a] + mod(slot[a] - old_lo[a], n) != lo[a] + mod(slot[a] - lo[a], n);
            if (changed) dirty[i] = 3;
        }
        for (int a = 0; a < 3; ++a) clip.center[a] = center[a];
        clip.valid = 1;
        plan.clipmap_mask |= 1u << c;

        for (uint32_t i = 0; i < per_clipmap; ++i) {
            if (!dirty[i]) continue;
            const int32_t slot[3] = {int32_t(i) % n, int32_t(i) / n % n, int32_t(i) / (n * n)};
            int32_t rel[3];
            float box_min[3], box_max[3], middle[3];
            for (int a = 0; a < 3; ++a) {
                rel[a] = mod(slot[a] - lo[a], n);
                const float page_min = float(lo[a] + rel[a]) * size;
                box_min[a] = page_min - influence;
                box_max[a] = page_min + size + influence;
                middle[a] = page_min + 0.5f * size;
            }
            found.clear();
            if (!scene_overlap(s, box_min, box_max, found)) return false;
            uint32_t keep = 0;
            for (uint32_t k = 0; k < found.size(); ++k) {
                const Instance& inst = s.instance_slots[found[k]];
                float radius_sq = 0.0f;
                for (int a = 0; a < 3; ++a) {
                    const float e = (inst.bounds_max[a] - inst.bounds_min[a]) * 0.5f;
                    radius_sq += e * e;
                }
                if (radius_sq < min_radius * min_radius) continue;
                if (instance_distance(s, found[k], middle, reach + voxel) > reach) continue;
                found[keep++] = found[k];
            }

            const uint32_t base = c * per_clipmap + i;
            const uint32_t full_entry = base + (v.layers - 1u) * v.desc.clipmap_count * per_clipmap;
            const uint32_t old_static = v.layers == 2u ? v.table[base] : AGES_SDF_INVALID_PAGE;
            bool retry = false;
            ages_sdf_page_job job = {};
            job.page_coord = uint32_t(rel[0]) | uint32_t(rel[1]) << 10 | uint32_t(rel[2]) << 20;
            job.clipmap = c;

            const auto collect = [&](int want_static) {  // 1 static, 0 dynamic, -1 all
                list.clear();
                for (uint32_t k = 0; k < keep; ++k) {
                    const bool is_static = (s.instance_slots[found[k]].desc.flags & AGES_SDF_INSTANCE_STATIC) != 0;
                    if (want_static >= 0 && is_static != (want_static == 1)) continue;
                    if (found[k] < object_of_slot.size() && object_of_slot[found[k]] != UINT32_MAX &&
                        !list.push(object_of_slot[found[k]]))
                        return false;
                }
                return true;
            };
            const auto emit = [&](Array<ages_sdf_page_job>& jobs) {
                job.object_offset = plan.page_objects.size();
                job.object_count = list.size();
                return plan.page_objects.append(list.data(), list.size()) && jobs.push(job);
            };

            uint32_t static_page = old_static;
            if (v.layers == 2u && (dirty[i] & 1u)) {
                if (!collect(1)) return false;
                if (list.empty()) {
                    if (static_page != AGES_SDF_INVALID_PAGE) v.free_pages.push(static_page);
                    static_page = AGES_SDF_INVALID_PAGE;
                } else {
                    if (static_page == AGES_SDF_INVALID_PAGE) static_page = alloc_page(v);
                    if (static_page == AGES_SDF_INVALID_PAGE) {
                        retry = true;
                    } else {
                        job.page_index = static_page;
                        job.layer = 0;
                        job.parent_page = AGES_SDF_INVALID_PAGE;
                        if (!emit(plan.jobs)) return false;
                    }
                }
                set_entry(v, plan, base, static_page);
            }

            // The full layer owns a page only where something dynamic is near;
            // elsewhere it points at the static page.
            const uint32_t current = v.table[full_entry];
            const bool owns = current != AGES_SDF_INVALID_PAGE && (v.layers == 1u || current != old_static);
            if (!collect(v.layers == 2u ? 0 : -1)) return false;
            uint32_t page = static_page;
            if (v.layers == 1u) page = AGES_SDF_INVALID_PAGE;
            if (list.empty()) {
                if (owns) v.free_pages.push(current);
            } else {
                const uint32_t own = owns ? current : alloc_page(v);
                if (own == AGES_SDF_INVALID_PAGE) {
                    retry = true;
                } else {
                    page = own;
                    job.page_index = own;
                    job.layer = 1;
                    job.parent_page = static_page;
                    if (!emit(full_jobs)) return false;
                }
            }
            set_entry(v, plan, full_entry, page);
            if (!retry) dirty[i] = 0;
        }
    }
    if (!plan.jobs.append(full_jobs.data(), full_jobs.size())) return false;

    if (v.write_whole_table) {  // the GPU copy is unknown
        plan.table.clear();
        for (uint32_t i = 0; i < v.table.size(); ++i) plan.table.push(ages_sdf_word_write{i, v.table[i]});
        v.write_whole_table = 0;
    }
    return true;
}

}  // namespace ages::sdf
