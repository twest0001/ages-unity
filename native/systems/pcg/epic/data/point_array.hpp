// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/PCGPointArray.h, Public/Data/PCGBasePointData.h,
//   Public/Data/PCGPointArrayData.h, Public/Helpers/PCGPointHelpers.h, Private/Data/PCGBasePointData.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Structure-of-arrays points. Each property is either one value shared by every
// point or a full array. Transforms, bounds and colours are in host axes.
#ifndef AGES_PCG_EPIC_POINT_ARRAY_HPP
#define AGES_PCG_EPIC_POINT_ARRAY_HPP

#include "ages/core/array.hpp"
#include "epic/data/math.hpp"

namespace ages {
namespace pcg {

// One point, all built-in properties.
struct Point {
    Xform transform;
    Vec3 bounds_min;
    Vec3 bounds_max;
    Vec4 color;
    float density;
    float steepness;
    int32_t seed;
};

inline Point default_point()
{
    Point p;
    p.transform = xform_identity();
    p.bounds_min = v3s(-1.0);
    p.bounds_max = v3s(1.0);
    p.color = Vec4{1, 1, 1, 1};
    p.density = 1.0f;
    p.steepness = 0.5f;
    p.seed = 0;
    return p;
}

template <class T>
class Column {
public:
    void init(ages::Host host, const T& value)
    {
        values_.init(host, AGES_MEM_GENERAL);
        single_ = value;
    }
    bool is_single() const { return values_.empty(); }
    const T& get(uint32_t i) const { return values_.empty() ? single_ : values_[i]; }
    const T& single() const { return single_; }
    // All elements equal `value`; frees the array.
    void fill(const T& value)
    {
        values_.reset();
        single_ = value;
    }
    // Expand to `count` elements (each the single value). count == 0 stays single.
    bool materialize(uint32_t count)
    {
        if (!values_.empty() || count == 0) return true;
        if (!values_.resize(count)) return false;
        for (uint32_t i = 0; i < count; ++i) values_[i] = single_;
        return true;
    }
    // Keeps the array single while every written value is bit-identical.
    bool set(uint32_t i, const T& value, uint32_t count)
    {
        if (values_.empty()) {
            if (memcmp(&single_, &value, sizeof(T)) == 0) return true;
            const T v = value;
            if (!materialize(count)) return false;
            values_[i] = v;
            return true;
        }
        values_[i] = value;
        return true;
    }
    // Writable full array (materialized first). Null on allocation failure.
    T* data(uint32_t count) { return materialize(count) ? values_.data() : nullptr; }
    const T* array() const { return values_.empty() ? nullptr : values_.data(); }
    bool resize(uint32_t old_count, uint32_t new_count)
    {
        if (values_.empty()) return true;
        if (!values_.resize(new_count)) return false;
        for (uint32_t i = old_count; i < new_count; ++i) values_[i] = single_;
        return true;
    }
    // Collapse back to a single value when all elements are equal.
    void compact()
    {
        for (uint32_t i = 1; i < values_.size(); ++i)
            if (memcmp(&values_[0], &values_[i], sizeof(T)) != 0) return;
        if (!values_.empty()) fill(T(values_[0]));
    }
    uint64_t bytes() const { return uint64_t(values_.capacity()) * sizeof(T); }

private:
    ages::Array<T> values_;
    T single_{};
};

class PointArray {
public:
    void init(ages::Host host)
    {
        const Point d = default_point();
        count_ = 0;
        transform.init(host, d.transform);
        density.init(host, d.density);
        bounds_min.init(host, d.bounds_min);
        bounds_max.init(host, d.bounds_max);
        color.init(host, d.color);
        steepness.init(host, d.steepness);
        seed.init(host, d.seed);
    }
    uint32_t size() const { return count_; }

    // New points take each column's single value (or the default for full columns).
    bool resize(uint32_t n)
    {
        if (n > AGES_PCG_MAX_POINTS_PER_DATA) return false;
        const bool ok = transform.resize(count_, n) && density.resize(count_, n) && bounds_min.resize(count_, n) &&
                        bounds_max.resize(count_, n) && color.resize(count_, n) && steepness.resize(count_, n) &&
                        seed.resize(count_, n);
        if (ok) count_ = n;
        return ok;
    }
    Point get(uint32_t i) const
    {
        Point p;
        p.transform = transform.get(i);
        p.density = density.get(i);
        p.bounds_min = bounds_min.get(i);
        p.bounds_max = bounds_max.get(i);
        p.color = color.get(i);
        p.steepness = steepness.get(i);
        p.seed = seed.get(i);
        return p;
    }
    bool set(uint32_t i, const Point& p)
    {
        return transform.set(i, p.transform, count_) && density.set(i, p.density, count_) &&
               bounds_min.set(i, p.bounds_min, count_) && bounds_max.set(i, p.bounds_max, count_) &&
               color.set(i, p.color, count_) && steepness.set(i, p.steepness, count_) && seed.set(i, p.seed, count_);
    }
    // The first point seeds the single values, so uniform properties stay compact.
    bool push(const Point& p)
    {
        if (count_ == 0) {
            transform.fill(p.transform);
            density.fill(p.density);
            bounds_min.fill(p.bounds_min);
            bounds_max.fill(p.bounds_max);
            color.fill(p.color);
            steepness.fill(p.steepness);
            seed.fill(p.seed);
            count_ = 1;
            return true;
        }
        if (!resize(count_ + 1)) return false;
        return set(count_ - 1, p);
    }
    bool append(const PointArray& src)
    {
        for (uint32_t i = 0; i < src.size(); ++i)
            if (!push(src.get(i))) return false;
        return true;
    }
    bool copy_from(const PointArray& src)
    {
        if (!resize(0)) return false;
        transform.fill(src.transform.single());
        density.fill(src.density.single());
        bounds_min.fill(src.bounds_min.single());
        bounds_max.fill(src.bounds_max.single());
        color.fill(src.color.single());
        steepness.fill(src.steepness.single());
        seed.fill(src.seed.single());
        count_ = src.count_;
        return copy_column(transform, src.transform) && copy_column(density, src.density) &&
               copy_column(bounds_min, src.bounds_min) && copy_column(bounds_max, src.bounds_max) &&
               copy_column(color, src.color) && copy_column(steepness, src.steepness) && copy_column(seed, src.seed);
    }
    void compact()
    {
        transform.compact();
        density.compact();
        bounds_min.compact();
        bounds_max.compact();
        color.compact();
        steepness.compact();
        seed.compact();
    }
    uint64_t bytes() const
    {
        return transform.bytes() + density.bytes() + bounds_min.bytes() + bounds_max.bytes() + color.bytes() +
               steepness.bytes() + seed.bytes();
    }

    Column<Xform> transform;
    Column<float> density;
    Column<Vec3> bounds_min;
    Column<Vec3> bounds_max;
    Column<Vec4> color;
    Column<float> steepness;
    Column<int32_t> seed;

private:
    template <class T>
    bool copy_column(Column<T>& to, const Column<T>& from)
    {
        if (from.is_single()) return true;
        T* out = to.data(count_);
        if (!out) return false;
        memcpy(static_cast<void*>(out), from.array(), size_t(count_) * sizeof(T));
        return true;
    }
    uint32_t count_ = 0;
};

inline Point point_to_c(const Frame& f, const Point& p)
{
    Point c = p;
    c.transform = f.to_c(p.transform);
    const Box b = f.to_c(box(p.bounds_min, p.bounds_max));
    c.bounds_min = b.min;
    c.bounds_max = b.max;
    return c;
}
inline Point point_to_h(const Frame& f, const Point& p)
{
    Point h = p;
    h.transform = f.to_h(p.transform);
    const Box b = f.to_h(box(p.bounds_min, p.bounds_max));
    h.bounds_min = b.min;
    h.bounds_max = b.max;
    return h;
}

/* ---- density maths --------------------------------------------------------- */
// Bounds within which a point has any density: (2 - steepness) * bounds.
inline Box local_density_bounds(float steepness, Vec3 lo, Vec3 hi)
{
    const double k = 2.0f - steepness;
    return box(lo * k, hi * k);
}
inline Box local_density_bounds(const Point& p) { return local_density_bounds(p.steepness, p.bounds_min, p.bounds_max); }
inline Box density_bounds(const Point& p) { return box_transform(local_density_bounds(p), p.transform); }

// Normalized distance past the full-density core on each local axis; false outside.
bool distance_ratios(const Point& p, Vec3 position, Vec3* out_ratios);
// Density of the point at `position` (trilinear falloff).
double manhattan_density(const Point& p, Vec3 position);
double inverse_euclidean_distance(const Point& p, Vec3 position);
double overlap_ratio(const Box& numerator, const Box& denominator);
// Fraction of overlap between the point's density bounds and a query box given by
// its local bounds and transform.
double volume_overlap(const Point& p, const Box& query_bounds, const Xform& query_transform);

// What a query contributes from one overlapping point.
struct Contribution {
    uint32_t index;
    double value;
};
struct ProjectionFlags {
    bool positions = true;
    bool rotations = true;
    bool scales = false;
};
// Weighted blend of the contributing points, as the original point-data projection.
// `max_index` receives the strongest contributor (for attribute inheritance).
bool blend_contributions(const PointArray& points, const Contribution* items, uint32_t count, const Xform& query,
                         bool in_volume, const ProjectionFlags& flags, Point* out, uint32_t* max_index);

}  // namespace pcg
}  // namespace ages

#endif
