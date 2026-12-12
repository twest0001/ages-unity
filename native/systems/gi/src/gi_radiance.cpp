// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// World-space probe clipmaps (see RadianceCache in gi_internal.hpp). Our own
// implementation of the published idea: nested grids around the camera, probes
// allocated where something needs lighting, traced on a budget, oldest first.
#include "gi_internal.hpp"

namespace ages {
namespace gi {
namespace {

// Cell coordinates stay far inside int32 whatever the host passes.
int32_t cell_of(double position, float cell_size)
{
    double c = __builtin_floor(position / double(cell_size));
    if (!(c > -1.0e9)) c = -1.0e9;
    if (c > 1.0e9) c = 1.0e9;
    return int32_t(c);
}

uint32_t wrap(int32_t v, uint32_t n)
{
    const int32_t m = v % int32_t(n);
    return uint32_t(m < 0 ? m + int32_t(n) : m);
}

}  // namespace

bool RadianceCache::init(Host host, const ages_gi_settings& settings)
{
    probes_.init(host, AGES_MEM_STATE);
    free_.init(host, AGES_MEM_STATE);
    table_.init(host, AGES_MEM_STATE);
    levels_ = settings.clipmap_count;
    res_ = settings.grid_resolution;
    keep_frames_ = settings.probe_keep_frames;
    cell_size_ = settings.probe_cell_size;
    if (!probes_.resize(settings.max_probes) || !free_.reserve(settings.max_probes) ||
        !table_.resize(levels_ * res_ * res_ * res_))
        return false;
    clear();
    return true;
}

void RadianceCache::clear()
{
    free_.clear();
    for (uint32_t i = probes_.size(); i > 0; --i) {
        memset(&probes_[i - 1], 0, sizeof(Probe));
        free_.push(i - 1);  // capacity reserved in init; hands out 0 first
    }
    if (table_.size()) memset(table_.data(), 0xFF, size_t(table_.size()) * sizeof(uint32_t));
    memset(min_, 0, sizeof(min_));
    high_water_ = alive_ = dropped_ = 0;
}

uint32_t RadianceCache::table_index(uint32_t level, const int32_t cell[3]) const
{
    return level * res_ * res_ * res_ + wrap(cell[0], res_) +
           res_ * (wrap(cell[1], res_) + res_ * wrap(cell[2], res_));
}

bool RadianceCache::inside(uint32_t level, const int32_t cell[3]) const
{
    for (int a = 0; a < 3; ++a) {
        const int64_t d = int64_t(cell[a]) - min_[level][a];
        if (d < 0 || d >= int64_t(res_)) return false;
    }
    return true;
}

void RadianceCache::release(uint32_t index)
{
    Probe& p = probes_[index];
    uint32_t& slot = table_[table_index(p.level, p.cell)];
    if (slot == index) slot = AGES_GI_INVALID_INDEX;
    p.alive = 0;
    --alive_;
    free_.push(index);  // never exceeds the reserved capacity
}

void RadianceCache::begin_frame(const double camera[3], uint32_t frame)
{
    frame_ = frame;
    dropped_ = 0;
    for (uint32_t l = 0; l < levels_; ++l)
        for (int a = 0; a < 3; ++a) min_[l][a] = cell_of(camera[a], cell_size(l)) - int32_t(res_ / 2);
    for (uint32_t i = 0; i < high_water_; ++i)
        if (probes_[i].alive && !inside(probes_[i].level, probes_[i].cell)) release(i);
}

void RadianceCache::touch(uint32_t level, const int32_t cell[3])
{
    if (!inside(level, cell)) return;
    uint32_t& slot = table_[table_index(level, cell)];
    if (slot != AGES_GI_INVALID_INDEX) {
        probes_[slot].last_used = frame_;
        return;
    }
    if (free_.empty()) {
        ++dropped_;
        return;
    }
    const uint32_t index = free_.back();
    free_.pop();
    Probe& p = probes_[index];
    memset(&p, 0, sizeof(p));
    memcpy(p.cell, cell, sizeof(p.cell));
    p.level = level;
    p.alive = 1;
    p.last_used = frame_;
    slot = index;
    ++alive_;
    if (index + 1 > high_water_) high_water_ = index + 1;
}

void RadianceCache::request(const double position[3])
{
    for (uint32_t l = 0; l < levels_; ++l) {
        const float s = cell_size(l);
        // Lower corner of the 2x2x2 cell centres around the position.
        int32_t base[3];
        for (int a = 0; a < 3; ++a) base[a] = cell_of(position[a] - 0.5 * double(s), s);
        const int32_t far_corner[3] = {base[0] + 1, base[1] + 1, base[2] + 1};
        if (!inside(l, base) || !inside(l, far_corner)) continue;  // try the next coarser clipmap
        for (uint32_t k = 0; k < 8; ++k) {
            const int32_t cell[3] = {base[0] + int32_t(k & 1), base[1] + int32_t((k >> 1) & 1),
                                     base[2] + int32_t(k >> 2)};
            touch(l, cell);
        }
        return;
    }
}

bool RadianceCache::schedule(uint32_t budget, Array<uint64_t>& scratch, Array<uint32_t>& out)
{
    out.clear();
    scratch.clear();
    for (uint32_t i = 0; i < high_water_; ++i) {
        Probe& p = probes_[i];
        if (!p.alive) continue;
        if (frame_ - p.last_used > keep_frames_) {
            release(i);
            continue;
        }
        // Never traced first (fine clipmaps before coarse); then the oldest,
        // with coarse clipmaps ageing more slowly.
        const uint32_t rank = p.last_traced == 0 ? 0xFFFFFFFFu - p.level : (frame_ - p.last_traced) >> p.level;
        if (!scratch.push((uint64_t(~rank) << 32) | i)) return false;
    }
    sort_u64(scratch.data(), scratch.size());
    const uint32_t n = scratch.size() < budget ? scratch.size() : budget;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t i = uint32_t(scratch[k]);
        if (!out.push(i)) return false;
        probes_[i].last_traced = frame_;
        if (!probes_[i].has_radiance) probes_[i].has_radiance = frame_;
    }
    return true;
}

void RadianceCache::lighting_changed()
{
    for (uint32_t i = 0; i < high_water_; ++i) probes_[i].last_traced = 0;
}

void RadianceCache::clipmap(uint32_t level, const double camera[3], ages_gi_gpu_clipmap* out) const
{
    const float s = cell_size(level);
    out->origin = dmath::v3(float(double(min_[level][0]) * s - camera[0]), float(double(min_[level][1]) * s - camera[1]),
                            float(double(min_[level][2]) * s - camera[2]));
    out->cell_size = s;
    for (int a = 0; a < 3; ++a) out->base[a] = wrap(min_[level][a], res_);
    out->resolution = res_;
}

void RadianceCache::probe(uint32_t index, const double camera[3], ages_gi_gpu_probe* out) const
{
    memset(out, 0, sizeof(*out));
    const Probe& p = probes_[index];
    if (!p.alive) return;
    const float s = cell_size(p.level);
    out->position = dmath::v3(float((double(p.cell[0]) + 0.5) * s - camera[0]),
                              float((double(p.cell[1]) + 0.5) * s - camera[1]),
                              float((double(p.cell[2]) + 0.5) * s - camera[2]));
    out->flags = AGES_GI_PROBE_VALID | (p.level << AGES_GI_PROBE_LEVEL_SHIFT);
    if (p.has_radiance && p.has_radiance < frame_) out->flags |= AGES_GI_PROBE_TRACED;
}

}  // namespace gi
}  // namespace ages
