// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Data/PCGBasePointData.cpp (point octree queries)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/data/point_index.hpp"

#include <algorithm>

#include "epic/data/data.hpp"

namespace ages {
namespace pcg {

namespace {

constexpr int64_t kBias = 1 << 20;

int64_t cell_of(double v, double inv_cell)
{
    const double c = dfloor(v * inv_cell);
    return c < double(-kBias) ? -kBias : (c > double(kBias - 1) ? kBias - 1 : int64_t(c));
}
uint64_t cell_key(int64_t x, int64_t y, int64_t z)
{
    return (uint64_t(z + kBias) << 42) | (uint64_t(y + kBias) << 21) | uint64_t(x + kBias);
}

}  // namespace

bool PointIndex::build(double min_cell)
{
    const uint32_t n = boxes.size();
    double extent_sum = 0;
    max_half = v3(0, 0, 0);
    for (uint32_t i = 0; i < n; ++i) {
        const Vec3 half = box_extent(boxes[i]);
        max_half = vmax(max_half, half);
        extent_sum += comp_max(half);
    }
    double cell = n ? 4.0 * extent_sum / n : 1.0;
    if (cell < min_cell) cell = min_cell;
    if (!(cell > 1e-6)) cell = 1.0;
    inv_cell = 1.0 / cell;
    if (!entries.resize(n)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        const Vec3 c = box_center(boxes[i]);
        entries[i] = Entry{cell_key(cell_of(c.x, inv_cell), cell_of(c.y, inv_cell), cell_of(c.z, inv_cell)), i, 0};
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.key != b.key ? a.key < b.key : a.index < b.index;
    });
    return true;
}

bool PointIndex::query(const Box& q, ages::Array<uint32_t>& out) const
{
    out.clear();
    if (!box_valid(q) || entries.empty()) return true;
    const Vec3 lo = q.min - max_half, hi = q.max + max_half;
    const int64_t x0 = cell_of(lo.x, inv_cell), x1 = cell_of(hi.x, inv_cell);
    const int64_t y0 = cell_of(lo.y, inv_cell), y1 = cell_of(hi.y, inv_cell);
    const int64_t z0 = cell_of(lo.z, inv_cell), z1 = cell_of(hi.z, inv_cell);
    const double rows = double(y1 - y0 + 1) * double(z1 - z0 + 1);
    if (rows > 64.0 && rows > entries.size() / 4.0) {  // scanning is cheaper
        for (uint32_t i = 0; i < boxes.size(); ++i)
            if (box_intersects(boxes[i], q) && !out.push(i)) return false;
        return true;
    }
    for (int64_t z = z0; z <= z1; ++z) {
        for (int64_t y = y0; y <= y1; ++y) {
            const uint64_t first = cell_key(x0, y, z), last = cell_key(x1, y, z);
            const Entry* e = std::lower_bound(entries.begin(), entries.end(), first,
                                              [](const Entry& a, uint64_t k) { return a.key < k; });
            for (; e != entries.end() && e->key <= last; ++e)
                if (box_intersects(boxes[e->index], q) && !out.push(e->index)) return false;
        }
    }
    std::sort(out.begin(), out.end());
    return true;
}

const PointIndex* point_index(const PointData* d)
{
    PointData* self = const_cast<PointData*>(d);
    PointIndex* have = __atomic_load_n(&self->index, __ATOMIC_ACQUIRE);
    if (have) return have;
    ages::Host host = d->host;
    PointIndex* built = host.create<PointIndex>();
    if (!built) return nullptr;
    built->init(host);
    const uint32_t n = d->points.size();
    bool ok = built->boxes.resize(n);
    for (uint32_t i = 0; ok && i < n; ++i) built->boxes[i] = density_bounds(d->points.get(i));
    ok = ok && built->build();
    if (!ok) {
        host.destroy(built);
        return nullptr;
    }
    PointIndex* expected = nullptr;
    if (__atomic_compare_exchange_n(&self->index, &expected, built, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return built;
    host.destroy(built);  // another task won
    return expected;
}

void point_index_free(ages::Host& host, PointIndex* index) { host.destroy(index); }

}  // namespace pcg
}  // namespace ages
