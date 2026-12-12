// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Metadata/PCGAttributePropertySelector.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// pcg.selectors: every selector form parses, reads and writes; bad ones are
// rejected, and a node with one fails with BAD_SELECTOR.
#include <math.h>

#include "harness.hpp"

using namespace pcg_test;

int main()
{
    Harness h;
    Point p = default_point();
    p.transform.pos = v3(1, 2, 3);
    p.bounds_min = v3(-1, -2, -3);
    p.bounds_max = v3(3, 4, 5);
    p.density = 0.25f;
    p.seed = 77;
    PointData* data = h.points({p, p});
    h.attribute(data, "Height", {5, 6});
    const int32_t vec = data->elements.create(h.id("Offset"), AGES_PCG_ATTR_VEC3, value_vec3(v3(3, 0, 4)));
    CHECK(vec >= 0);
    const AccessTarget target = access(data);

    const auto read = [&](const char* text, Value* out) {
        Selector s;
        CHECK(selector_parse(text, &s));
        h.id("Height");
        return selector_read(target, selector_resolve(s, selector_attribute(ages_name_id("Height")), nullptr), 1, out);
    };
    const auto number = [&](const char* text, double want) {
        Value v;
        CHECK(read(text, &v));
        if (fabs(value_number(v) - want) > 1e-6) fprintf(stderr, "%s: %f != %f\n", text, value_number(v), want);
        CHECK(fabs(value_number(v) - want) <= 1e-6);
    };
    const auto vector = [&](const char* text, double x, double y, double z) {
        Value v;
        CHECK(read(text, &v));
        if (fabs(v.d[0] - x) + fabs(v.d[1] - y) + fabs(v.d[2] - z) > 1e-6)
            fprintf(stderr, "%s: %f %f %f\n", text, v.d[0], v.d[1], v.d[2]);
        CHECK(fabs(v.d[0] - x) + fabs(v.d[1] - y) + fabs(v.d[2] - z) <= 1e-6);
    };

    vector("$Position", 1, 2, 3);
    vector("$Scale", 1, 1, 1);
    vector("$BoundsMin", -1, -2, -3);
    vector("$BoundsMax", 3, 4, 5);
    vector("$Extents", 2, 3, 4);
    vector("$LocalCenter", 1, 1, 1);
    vector("$LocalSize", 4, 6, 8);
    vector("$ScaledLocalSize", 4, 6, 8);
    number("$Density", 0.25);
    number("$Steepness", 0.5);
    number("$Seed", 77);
    number("$Index", 1);
    number("$Position.X", 1);
    number("$Position.Y", 2);
    number("$Position.Z", 3);
    number("$Color.R", 1);
    number("$Color.A", 1);
    number("$Position.Length", sqrt(14.0));
    number("$Position.SquaredLength", 14);
    number("$Position.Sum", 6);
    number("$Position.Min", 1);
    number("$Position.Max", 3);
    number("$Transform.Position.Y", 2);
    number("$Transform.Scale.X", 1);
    vector("$Rotation.Forward", 0, 1, 0);
    vector("$Rotation.Right", 1, 0, 0);
    vector("$Rotation.Up", 0, 0, 1);
    number("$Rotation.Pitch", 0);
    number("$Rotation.Yaw", 0);
    number("$Rotation.Roll", 0);
    number("Height", 6);
    number("@Elements.Height", 6);
    number("@Points.Height", 6);
    number("@Last", 6);
    vector("Offset", 3, 0, 4);
    number("Offset.Length", 5);
    number("Offset.X", 3);
    vector("Offset.Normalized", 0.6, 0, 0.8);

    const auto write = [&](const char* text, const Value& v) {
        Selector s;
        CHECK(selector_parse(text, &s));
        return selector_write(target, s, 1, v);
    };
    CHECK(write("$Position.Z", value_f64(9)));
    number("$Position.Z", 9);
    CHECK(write("$Density", value_f64(0.5)));
    number("$Density", 0.5);
    CHECK(write("$Seed", value_i32(5)));
    number("$Seed", 5);
    CHECK(write("$Rotation.Yaw", value_f64(90)));
    vector("$Rotation.Forward", 1, 0, 0);
    CHECK(write("$Extents", value_vec3(v3(1, 1, 1))));
    vector("$BoundsMin", 0, 0, 0);
    vector("$BoundsMax", 2, 2, 2);
    CHECK(write("Offset.Y", value_f64(2)));
    vector("Offset", 3, 2, 4);
    CHECK(write("Made", value_i32(3)));
    number("Made", 3);
    CHECK(write("@Data.Note", value_f64(2.5)));
    number("@Data.Note", 2.5);
    CHECK(!write("$Index", value_i32(0)));
    // Point 0 was not written.
    Value v;
    Selector s;
    CHECK(selector_parse("$Density", &s) && selector_read(target, s, 0, &v) && fabs(v.d[0] - 0.25) < 1e-6);

    const char* bad[] = {"", "$", "$Nope", "@", "@Nope.x", "$Position.Q", "a.b", "$Density.", ".X",
                         "$Position.X.X.X.X.X", "@Data", "@Elements."};
    for (const char* text : bad) {
        Selector out;
        if (selector_parse(text, &out)) fprintf(stderr, "accepted '%s'\n", text);
        CHECK(!selector_parse(text, &out));
    }

    ages_pcg_self_pruning_settings settings = *static_cast<const ages_pcg_self_pruning_settings*>(
        h.reg.find(AGES_PCG_NODE_SELF_PRUNING)->default_settings);
    settings.comparison_sel = h.str("$Nope");
    const Result r = h.run(AGES_PCG_NODE_SELF_PRUNING, &settings, {{data}});
    CHECK(!r.ok && r.diags.size() == 1 && r.diags[0].code == AGES_PCG_DIAG_BAD_SELECTOR);

    puts("AGES-PASS pcg.selectors");
    return 0;
}
