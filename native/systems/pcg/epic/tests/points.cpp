// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Helpers/PCGPointHelpers.h, Private/Helpers/PCGPointHelpers.cpp,
//   Private/Data/PCGBasePointData.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// pcg.points: density bounds, density falloff, overlap, and sampling and
// projecting point data, against values worked out by hand.
#include <math.h>

#include "harness.hpp"

using namespace pcg_test;

static bool near(double a, double b) { return fabs(a - b) < 1e-6; }

int main()
{
    // A 2 x 2 x 2 point with steepness 0.5 has density inside 1.5 x its bounds.
    Point p = default_point();
    Box d = density_bounds(p);
    CHECK(near(d.min.x, -1.5) && near(d.max.z, 1.5));
    p.steepness = 1.0f;
    d = density_bounds(p);
    CHECK(near(d.min.x, -1.0) && near(d.max.z, 1.0));
    p.steepness = 0.0f;
    p.density = 0.8f;
    CHECK(near(density_bounds(p).max.x, 2.0));
    // Steepness 0: full density at the centre, falling linearly to 0 at 2 x bounds.
    CHECK(near(manhattan_density(p, v3(0, 0, 0)), 0.8));
    CHECK(near(manhattan_density(p, v3(1, 0, 0)), 0.4));
    CHECK(near(manhattan_density(p, v3(1, 1, 0)), 0.2));
    CHECK(near(manhattan_density(p, v3(2.5, 0, 0)), 0.0));

    CHECK(near(overlap_ratio(box(v3(0, 0, 0), v3(1, 1, 1)), box(v3(0, 0, 0), v3(2, 2, 2))), 0.125));
    // An invalid FBox is all zeros in UE: no overlap. A flat denominator axis counts as 1.
    CHECK(near(overlap_ratio(box(v3(0, 0, 0), v3(0, 0, 0)), box(v3(0, 0, 0), v3(1, 1, 1))), 0.0));
    CHECK(near(overlap_ratio(box(v3(0, 0, 0), v3(1, 1, 0)), box(v3(0, 0, 0), v3(2, 2, 0))), 0.25));

    {
        Harness h;
        Point a = default_point();
        a.steepness = 1.0f;
        a.density = 0.6f;
        a.transform.pos = v3(10, 0, 0);
        a.color = Vec4{1, 0, 0, 1};
        PointData* data = h.points({a});
        Xform query = xform_identity();
        query.pos = v3(10.5, 0, 0);
        Point out;
        // A point-sized query inside a hard point takes its density and colour.
        CHECK(spatial_sample(data, query, box(v3s(-0.0), v3s(0.0)), &out, nullptr));
        CHECK(near(out.density, 0.6f) && near(out.color.x, 1.0) && near(out.color.y, 0.0));
        query.pos = v3(12, 0, 0);
        CHECK(!spatial_sample(data, query, box(v3s(-0.0), v3s(0.0)), &out, nullptr) || out.density == 0.0f);

        // Projection moves the query onto the contributing point.
        query.pos = v3(10.5, 0.25, 0);
        const ProjectionFlags flags;
        CHECK(spatial_project(data, query, box(v3s(-0.5), v3s(0.5)), flags, &out, nullptr));
        CHECK(near(out.transform.pos.x, 10) && near(out.transform.pos.y, 0));
        CHECK(near(out.density, 0.6f));
        query.pos = v3(100, 0, 0);
        CHECK(!spatial_project(data, query, box(v3s(-0.5), v3s(0.5)), flags, &out, nullptr));
    }

    puts("AGES-PASS pcg.points");
    return 0;
}
