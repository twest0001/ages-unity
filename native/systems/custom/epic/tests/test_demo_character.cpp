// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Internal/MuR/Operations.h (via custom_program.h)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* A hand-authored low-poly character: the model of the engine demo (the compiler
 * is not written yet). As a test it builds the model with every combination of
 * the discrete parameters. With a path argument it also writes the blob.
 * Units are metres, Y up, the character faces -Z, front faces wind clockwise. */
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "../../../geom/tests/test_host.hpp"
#include "ages/ages_customc.h"
#include "../../tests/vm_blob.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

using namespace blobtest;

namespace {

constexpr float PI = 3.14159265358979f;

struct V3 { float x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 normalize(V3 a)
{
    const float l = std::sqrt(dot(a, a));
    return l > 1e-9f ? a * (1.0f / l) : V3{0, 1, 0};
}

/* ---- skeleton --------------------------------------------------------------- */
struct BoneDef { const char* name; int parent; V3 at; /* model space */ };
const BoneDef BONES[] = {
    {"hips", -1, {0, 0.92f, 0}},        {"spine", 0, {0, 1.08f, 0}},       {"head", 1, {0, 1.52f, 0}},
    {"arm_l", 1, {-0.215f, 1.40f, 0}},  {"arm_r", 1, {0.215f, 1.40f, 0}},
    {"forearm_l", 3, {-0.285f, 1.13f, 0}}, {"forearm_r", 4, {0.285f, 1.13f, 0}},
    {"leg_l", 0, {-0.105f, 0.90f, 0}},  {"leg_r", 0, {0.105f, 0.90f, 0}},
    {"shin_l", 7, {-0.11f, 0.50f, 0}},  {"shin_r", 8, {0.11f, 0.50f, 0}},
};
enum Bone { HIPS, SPINE, HEAD, ARM_L, ARM_R, FOREARM_L, FOREARM_R, LEG_L, LEG_R, SHIN_L, SHIN_R, BONE_COUNT };

/* ---- mesh builder ----------------------------------------------------------- */
struct Part {
    std::vector<V3> p, n, bulge; /* bulge: the weight morph's offset at factor 1 */
    std::vector<float> uv;
    std::vector<uint16_t> bone;
    std::vector<uint32_t> index, id;
    uint32_t next_id = 0;

    explicit Part(uint32_t first_id) : next_id(first_id) {}

    /* A tube through rings; each ring is a centre and two half widths. A ring of
     * zero width closes an end. u goes round with 0.5 at the front. */
    struct Ring { V3 c; float rx, rz; int bone; float fat; };
    void tube(const std::vector<Ring>& rings, int sides, float v0 = 0.0f, float v1 = 1.0f)
    {
        const uint32_t base = uint32_t(p.size());
        const int count = int(rings.size());
        for (int r = 0; r < count; ++r) {
            const Ring& ring = rings[size_t(r)];
            const Ring& prev = rings[size_t(r ? r - 1 : r)];
            const Ring& next = rings[size_t(r + 1 < count ? r + 1 : r)];
            const V3 axis = normalize(next.c - prev.c);
            const V3 side = normalize(cross(axis, V3{0, 0, 1}));
            const V3 depth = normalize(cross(side, axis));
            for (int s = 0; s <= sides; ++s) {
                const float a = (float(s) / float(sides) - 0.5f) * 2.0f * PI;
                const float ca = std::cos(a), sa = std::sin(a);
                /* a = 0 faces the front (-depth when depth is +Z). */
                const float front = depth.z > 0 ? -1.0f : 1.0f;
                const V3 radial = side * (sa * ring.rx) + depth * (front * ca * ring.rz);
                V3 normal = side * (sa / std::fmax(ring.rx, 1e-3f)) + depth * (front * ca / std::fmax(ring.rz, 1e-3f));
                /* tilt with the change of radius along the tube */
                const V3 d = next.c - prev.c;
                const float length = std::sqrt(dot(d, d));
                const float slope = length > 1e-5f
                    ? ((prev.rx + prev.rz) - (next.rx + next.rz)) * 0.5f / length : 0.0f;
                normal = normalize(normalize(normal) + axis * slope);
                if (ring.rx < 1e-4f) normal = r ? axis : axis * -1.0f;
                p.push_back(ring.c + radial);
                n.push_back(normal);
                bulge.push_back(radial * ring.fat);
                uv.push_back(float(s) / float(sides));
                uv.push_back(v0 + (v1 - v0) * float(r) / float(count - 1));
                bone.push_back(uint16_t(ring.bone));
                id.push_back(next_id++);
            }
        }
        for (int r = 0; r + 1 < count; ++r)
            for (int s = 0; s < sides; ++s) {
                const uint32_t a = base + uint32_t(r * (sides + 1) + s), b = a + 1, c = a + uint32_t(sides) + 1, d = c + 1;
                triangle(a, c, b);
                triangle(b, c, d);
            }
    }
    /* Skips slivers and orients the face along its vertex normals. */
    void triangle(uint32_t a, uint32_t b, uint32_t c)
    {
        const V3 face = cross(p[b] - p[a], p[c] - p[a]);
        if (dot(face, face) < 1e-14f) return;
        if (dot(face, n[a] + n[b] + n[c]) < 0) std::swap(b, c);
        index.insert(index.end(), {a, b, c});
    }
    void ball(V3 c, float rx, float ry, float rz, int bone_index, float fat = 0.0f, int sides = 14, int stacks = 8,
              float from = 0.0f, float to = 1.0f)
    {
        std::vector<Ring> rings;
        for (int i = 0; i <= stacks; ++i) {
            const float a = PI * (from + (to - from) * float(i) / float(stacks));
            const float w = std::sin(a);
            const bool pole = w < 1e-3f;
            rings.push_back({c + V3{0, -std::cos(a) * ry, 0}, pole ? 0.0f : w * rx, pole ? 0.0f : w * rz, bone_index, fat});
        }
        tube(rings, sides);
    }
};

/* ---- writer helpers ----------------------------------------------------------- */
struct Demo {
    Writer w;
    uint32_t skeleton = 0;
    uint32_t morph_deltas = 0, morphs = 0;

    Demo()
    {
        for (const BoneDef& b : BONES) {
            const V3 parent = b.parent >= 0 ? BONES[b.parent].at : V3{0, 0, 0};
            const V3 local = b.at - parent;
            ages_custom_bone bone = {};
            bone.name_id = ages_name_id(b.name);
            bone.parent = b.parent;
            bone.bind_local.rot.w = 1.0f;
            bone.bind_local.pos.x = local.x;
            bone.bind_local.pos.y = local.y;
            bone.bind_local.pos.z = local.z;
            bone.bind_local.scale.x = bone.bind_local.scale.y = bone.bind_local.scale.z = 1.0f;
            w.add(SEC_BONES, bone);
        }
        const SkeletonRec s = {0, BONE_COUNT};
        skeleton = w.add(SEC_SKELETONS, s);
    }

    template <class T>
    void stream(MeshRec& r, uint32_t s, const std::vector<T>& data)
    {
        while (w.sections[SEC_MESH_DATA].size() & 7u) w.sections[SEC_MESH_DATA].push_back(0);
        r.offset[s] = w.bytes(SEC_MESH_DATA, data.data(), data.size() * sizeof(T));
        r.streams |= 1u << s;
    }

    /* A MeshConstant op for the part. */
    Address mesh(const Part& part)
    {
        MeshRec r = {};
        r.vertex_count = uint32_t(part.p.size());
        r.index_count = uint32_t(part.index.size());
        r.influences = 4;
        r.skeleton = skeleton;
        std::vector<uint16_t> bones;
        std::vector<float> weights;
        for (uint16_t b : part.bone) {
            bones.insert(bones.end(), {b, 0, 0, 0});
            weights.insert(weights.end(), {1.0f, 0, 0, 0});
        }
        stream(r, STREAM_POSITIONS, part.p);
        stream(r, STREAM_NORMALS, part.n);
        stream(r, STREAM_UV0, part.uv);
        stream(r, STREAM_BONE_INDICES, bones);
        stream(r, STREAM_BONE_WEIGHTS, weights);
        stream(r, STREAM_INDICES, part.index);
        stream(r, STREAM_VERTEX_IDS, part.id);

        std::vector<MorphDelta> deltas;
        for (size_t v = 0; v < part.p.size(); ++v) {
            const V3 d = part.bulge[v];
            if (dot(d, d) < 1e-10f) continue;
            deltas.push_back({part.id[v], {d.x, d.y, d.z}, {0, 0, 0}});
        }
        r.first_morph = morphs;
        if (!deltas.empty()) {
            const MorphRec morph = {ages_name_id("weight"), uint32_t(deltas.size()), morph_deltas};
            w.add(SEC_MORPHS, morph);
            for (const MorphDelta& d : deltas) w.add(SEC_MORPH_DATA, d);
            morph_deltas += uint32_t(deltas.size());
            ++morphs;
            r.morph_count = 1;
        }
        const MeshConstantArgs args = {w.add(SEC_MESHES, r), skeleton};
        return w.op(OpType::MeshConstant, DataType::Mesh, args);
    }

    Address image(uint16_t width, uint16_t height, uint8_t format, const std::vector<uint8_t>& pixels)
    {
        ImageRec r = {};
        r.data_offset = w.bytes(SEC_IMAGE_DATA, pixels.data(), pixels.size());
        r.data_size = pixels.size();
        r.width = width;
        r.height = height;
        r.mips = 1;
        r.format = format;
        const ConstantArgs args = {w.add(SEC_IMAGES, r)};
        return w.op(OpType::ImageConstant, DataType::Image, args);
    }

    Address colour(float r, float g, float b)
    {
        const ColorConstantArgs args = {{r, g, b, 1.0f}};
        return w.op(OpType::ColorConstant, DataType::Color, args);
    }
    Address colour_param(const char* name, float r, float g, float b)
    {
        ParamRec p = {};
        p.name_id = ages_name_id(name);
        p.type = AGES_CUSTOM_PARAM_COLOR;
        p.max_value = 1.0f;
        p.default_value.type = p.type;
        p.default_value.f[0] = r;
        p.default_value.f[1] = g;
        p.default_value.f[2] = b;
        p.default_value.f[3] = 1.0f;
        std::strncpy(p.name, name, sizeof(p.name) - 1);
        const ParameterArgs args = {w.add(SEC_PARAMS, p)};
        return w.op(OpType::ColorParameter, DataType::Color, args);
    }
    Address bool_param(const char* name, bool value)
    {
        const ParameterArgs args = {w.param(name, AGES_CUSTOM_PARAM_BOOL, 0.0f, value)};
        return w.op(OpType::BoolParameter, DataType::Bool, args);
    }
    Address when(Address condition, Address yes, Address no, DataType type)
    {
        const ConditionalArgs args = {condition, yes, no};
        return w.op(OpType::Conditional, type, args);
    }
    /* base * colour (the parameter is linear, texels are sRGB). */
    Address tint(Address base, Address linear, Address mask = 0, uint8_t blend = AGES_CUSTOMC_BLEND_MULTIPLY)
    {
        const UnaryArgs convert = {linear};
        const Address srgb = w.op(OpType::ColorLinearToSrgb, DataType::Color, convert);
        const ImageLayerArgs args = {base, mask, srgb, blend, 0, 3, 0};
        return w.op(OpType::ImageLayerColor, DataType::Image, args);
    }
    Address surface(const char* name, Address mesh_at, uint64_t material, std::vector<SurfaceValueRef> values)
    {
        return w.op_list(OpType::SurfaceNew, DataType::Surface,
                         SurfaceNewArgs{mesh_at, ages_name_id(name), uint32_t(material), 0, uint32_t(values.size())},
                         values);
    }
};

SurfaceValueRef colour_value(Address at) { return {ages_name_id("_Color"), AGES_CUSTOM_VALUE_COLOR, at}; }
SurfaceValueRef texture_value(Address at) { return {ages_name_id("_MainTex"), AGES_CUSTOM_VALUE_IMAGE, at}; }

constexpr int TEX = 256;

std::vector<uint8_t> fabric(int seed, int weave)
{
    std::vector<uint8_t> out;
    uint32_t h = uint32_t(seed) * 2654435761u + 1u;
    for (int y = 0; y < TEX; ++y)
        for (int x = 0; x < TEX; ++x) {
            h = h * 1664525u + 1013904223u;
            int v = 232 + int(h >> 28) - 8;
            if (weave && ((x / weave + y / weave) & 1)) v -= 14;
            const uint8_t b = uint8_t(v < 0 ? 0 : v > 255 ? 255 : v);
            out.insert(out.end(), {b, b, b, 255});
        }
    return out;
}

/* A five-pointed star in a ring, centred on the chest (u 0.5, the front). */
std::vector<uint8_t> logo_mask()
{
    std::vector<uint8_t> out;
    const float cx = 0.5f, cy = 0.66f;
    for (int y = 0; y < TEX; ++y)
        for (int x = 0; x < TEX; ++x) {
            /* the chest is about twice as wide round as it is high */
            const float dx = ((float(x) + 0.5f) / TEX - cx) * 2.1f, dy = (float(y) + 0.5f) / TEX - cy;
            const float r = std::sqrt(dx * dx + dy * dy);
            float a = std::atan2(dx, dy); /* 0 points up */
            const float sector = 2.0f * PI / 5.0f;
            a = std::fabs(a - sector * std::floor(a / sector + 0.5f)) / (sector * 0.5f);
            const bool star = r < 0.115f * (1.0f - a) + 0.048f * a;
            const bool ring = r > 0.140f && r < 0.165f;
            out.push_back(star || ring ? 255 : 0);
        }
    return out;
}

std::vector<uint64_t> make_model(uint64_t* size)
{
    Demo d;
    Writer& w = d.w;

    /* ---- meshes ---- */
    Part skin(0);
    skin.ball({0, 1.65f, 0}, 0.125f, 0.145f, 0.128f, HEAD, 0.0f, 18, 12);
    skin.ball({0, 1.635f, -0.126f}, 0.022f, 0.030f, 0.026f, HEAD, 0.0f, 8, 6);
    skin.tube({{{0, 1.43f, 0}, 0.062f, 0.060f, SPINE, 0.2f}, {{0, 1.55f, 0}, 0.054f, 0.052f, HEAD, 0.1f}}, 12);
    for (int side = -1; side <= 1; side += 2) {
        const float s = float(side);
        const int arm = side < 0 ? ARM_L : ARM_R, fore = side < 0 ? FOREARM_L : FOREARM_R;
        skin.tube({{{s * 0.215f, 1.42f, 0}, 0.052f, 0.052f, arm, 0.25f}, {{s * 0.250f, 1.27f, 0}, 0.047f, 0.047f, arm, 0.25f},
                   {{s * 0.285f, 1.13f, 0}, 0.040f, 0.040f, arm, 0.2f}}, 12);
        skin.tube({{{s * 0.285f, 1.13f, 0}, 0.040f, 0.040f, fore, 0.2f}, {{s * 0.315f, 0.99f, 0}, 0.037f, 0.037f, fore, 0.15f},
                   {{s * 0.340f, 0.87f, 0}, 0.027f, 0.027f, fore, 0.05f}}, 12);
        skin.ball({s * 0.350f, 0.815f, 0}, 0.032f, 0.060f, 0.042f, fore, 0.0f, 10, 6);
    }

    Part shirt(1000);
    shirt.tube({{{0, 1.000f, 0}, 0.150f, 0.110f, HIPS, 0.55f},
                {{0, 1.080f, 0}, 0.143f, 0.104f, SPINE, 0.65f},
                {{0, 1.200f, 0}, 0.163f, 0.115f, SPINE, 0.48f},
                {{0, 1.320f, 0}, 0.192f, 0.125f, SPINE, 0.25f},
                {{0, 1.400f, 0}, 0.200f, 0.110f, SPINE, 0.12f},
                {{0, 1.455f, 0}, 0.135f, 0.085f, SPINE, 0.08f},
                {{0, 1.475f, 0}, 0.062f, 0.060f, SPINE, 0.1f}}, 28);
    const uint32_t sleeves_first = uint32_t(shirt.p.size());
    for (int side = -1; side <= 1; side += 2) {
        const float s = float(side);
        const int arm = side < 0 ? ARM_L : ARM_R, fore = side < 0 ? FOREARM_L : FOREARM_R;
        shirt.tube({{{s * 0.178f, 1.44f, 0}, 0.0f, 0.0f, arm, 0.0f},
                    {{s * 0.208f, 1.43f, 0}, 0.068f, 0.068f, arm, 0.25f},
                    {{s * 0.250f, 1.27f, 0}, 0.059f, 0.059f, arm, 0.25f},
                    {{s * 0.288f, 1.12f, 0}, 0.051f, 0.051f, arm, 0.2f}}, 12, 0.0f, 0.3f); /* below the logo in v */
        shirt.tube({{{s * 0.286f, 1.14f, 0}, 0.051f, 0.051f, fore, 0.2f},
                    {{s * 0.318f, 0.98f, 0}, 0.046f, 0.046f, fore, 0.15f},
                    {{s * 0.335f, 0.90f, 0}, 0.039f, 0.039f, fore, 0.08f}}, 12, 0.0f, 0.3f);
    }
    /* The mask of the sleeveless option: only the ids matter to the kernel. */
    Part sleeves(0);
    for (uint32_t v = sleeves_first; v < shirt.p.size(); ++v) {
        sleeves.p.push_back(shirt.p[v]);
        sleeves.n.push_back(shirt.n[v]);
        sleeves.bulge.push_back({0, 0, 0});
        sleeves.uv.insert(sleeves.uv.end(), {shirt.uv[2 * v], shirt.uv[2 * v + 1]});
        sleeves.bone.push_back(shirt.bone[v]);
        sleeves.id.push_back(shirt.id[v]);
    }

    Part pants(2000);
    pants.tube({{{0, 0.84f, 0}, 0.100f, 0.080f, HIPS, 0.4f},
                {{0, 0.92f, 0}, 0.158f, 0.112f, HIPS, 0.45f},
                {{0, 1.015f, 0}, 0.153f, 0.113f, HIPS, 0.55f}}, 28);
    for (int side = -1; side <= 1; side += 2) {
        const float s = float(side);
        const int leg = side < 0 ? LEG_L : LEG_R, shin = side < 0 ? SHIN_L : SHIN_R;
        pants.tube({{{s * 0.095f, 0.94f, 0}, 0.083f, 0.095f, leg, 0.30f},
                    {{s * 0.108f, 0.72f, 0}, 0.072f, 0.078f, leg, 0.30f},
                    {{s * 0.110f, 0.50f, 0}, 0.056f, 0.058f, leg, 0.18f}}, 14);
        pants.tube({{{s * 0.110f, 0.52f, 0}, 0.056f, 0.058f, shin, 0.18f},
                    {{s * 0.112f, 0.32f, 0}, 0.054f, 0.057f, shin, 0.18f},
                    {{s * 0.113f, 0.09f, 0}, 0.044f, 0.046f, shin, 0.08f}}, 14);
    }

    Part boots(3000);
    for (int side = -1; side <= 1; side += 2) {
        const float s = float(side);
        const int shin = side < 0 ? SHIN_L : SHIN_R;
        boots.ball({s * 0.113f, 0.052f, -0.035f}, 0.062f, 0.055f, 0.108f, shin, 0.0f, 14, 8);
        boots.tube({{{s * 0.113f, 0.05f, 0}, 0.055f, 0.058f, shin, 0.0f}, {{s * 0.113f, 0.16f, 0}, 0.053f, 0.055f, shin, 0.05f}}, 14);
    }

    Part eyes(4000);
    for (int side = -1; side <= 1; side += 2) eyes.ball({float(side) * 0.045f, 1.668f, -0.118f}, 0.016f, 0.020f, 0.012f, HEAD, 0.0f, 10, 6);

    Part hair_short(5000), hair_crest(6000), hair_long(7000);
    hair_short.ball({0, 1.672f, 0.008f}, 0.139f, 0.137f, 0.144f, HEAD, 0.0f, 18, 7, 0.60f, 1.0f);
    hair_crest.ball({0, 1.672f, 0.008f}, 0.134f, 0.131f, 0.138f, HEAD, 0.0f, 18, 6, 0.68f, 1.0f);
    for (int i = 0; i < 7; ++i) {
        const float a = (-0.30f + 0.13f * float(i)) * PI;
        const V3 root = {0, 1.66f + std::cos(a) * 0.13f, std::sin(a) * 0.13f};
        const V3 tip = {0, 1.66f + std::cos(a) * 0.27f, std::sin(a) * 0.27f};
        hair_crest.tube({{root, 0.030f, 0.036f, HEAD, 0.0f}, {tip, 0.0f, 0.0f, HEAD, 0.0f}}, 8);
    }
    hair_long.ball({0, 1.675f, 0.012f}, 0.146f, 0.142f, 0.150f, HEAD, 0.0f, 18, 8, 0.55f, 1.0f);
    hair_long.tube({{{0, 1.74f, 0.055f}, 0.135f, 0.095f, HEAD, 0.0f}, {{0, 1.60f, 0.095f}, 0.142f, 0.070f, HEAD, 0.0f},
                    {{0, 1.46f, 0.125f}, 0.140f, 0.050f, HEAD, 0.0f}, {{0, 1.34f, 0.140f}, 0.095f, 0.030f, SPINE, 0.0f},
                    {{0, 1.29f, 0.142f}, 0.0f, 0.0f, SPINE, 0.0f}}, 18);

    Part belt(8000);
    belt.tube({{{0, 0.985f, 0}, 0.161f, 0.121f, HIPS, 0.55f}, {{0, 1.035f, 0}, 0.157f, 0.118f, HIPS, 0.58f}}, 28);
    belt.ball({0, 1.01f, -0.122f}, 0.036f, 0.028f, 0.016f, HIPS, 0.0f, 10, 6);

    Part plates(9000);
    plates.tube({{{0, 1.130f, 0}, 0.172f, 0.127f, SPINE, 0.55f}, {{0, 1.240f, 0}, 0.194f, 0.141f, SPINE, 0.36f},
                 {{0, 1.340f, 0}, 0.213f, 0.146f, SPINE, 0.22f}, {{0, 1.420f, 0}, 0.190f, 0.120f, SPINE, 0.1f}}, 20);
    for (int side = -1; side <= 1; side += 2) {
        const float s = float(side);
        plates.ball({s * 0.232f, 1.420f, 0}, 0.098f, 0.085f, 0.098f, side < 0 ? ARM_L : ARM_R, 0.12f, 14, 6, 0.38f, 1.0f);
        const int fore = side < 0 ? FOREARM_L : FOREARM_R, shin = side < 0 ? SHIN_L : SHIN_R;
        plates.tube({{{s * 0.300f, 1.065f, 0}, 0.056f, 0.056f, fore, 0.15f}, {{s * 0.332f, 0.915f, 0}, 0.047f, 0.047f, fore, 0.08f}}, 12);
        plates.tube({{{s * 0.111f, 0.46f, 0}, 0.070f, 0.074f, shin, 0.16f}, {{s * 0.113f, 0.17f, 0}, 0.058f, 0.062f, shin, 0.08f}}, 14);
    }

    /* ---- parameters ---- */
    const ParameterArgs weight_param = {w.param("weight", AGES_CUSTOM_PARAM_SCALAR, 0.0f)};
    const Address weight = w.op(OpType::ScalarParameter, DataType::Scalar, weight_param);
    const Address skin_colour = d.colour_param("skin_tone", 0.62f, 0.36f, 0.22f);
    const Address shirt_colour = d.colour_param("shirt_colour", 0.03f, 0.16f, 0.55f);
    const Address pants_colour = d.colour_param("pants_colour", 0.045f, 0.045f, 0.06f);
    const Address hair_colour = d.colour_param("hair_colour", 0.10f, 0.045f, 0.015f);

    const char* styles[] = {"none", "short", "crest", "long"};
    const uint32_t hair_param = w.param("hair_style", AGES_CUSTOM_PARAM_ENUM, 0.0f, 1);
    {
        ParamRec* p = reinterpret_cast<ParamRec*>(w.sections[SEC_PARAMS].data()) + hair_param;
        p->first_option = 0;
        p->option_count = 4;
        p->max_value = 3.0f;
        for (int i = 0; i < 4; ++i) {
            ages_custom_option o = {};
            o.name_id = ages_name_id(styles[i]);
            o.value = i;
            std::strncpy(o.name, styles[i], sizeof(o.name) - 1);
            w.add(SEC_OPTIONS, o);
        }
    }
    const ParameterArgs hair_args = {hair_param};
    const Address hair_style = w.op(OpType::IntParameter, DataType::Int, hair_args);
    const Address logo = d.bool_param("logo", true);
    const Address armour = d.bool_param("armour", false);
    const Address sleeveless = d.bool_param("sleeveless", false);

    /* ---- graph ---- */
    auto morph = [&](const Part& part) {
        const MeshMorphArgs args = {ages_name_id("weight"), d.mesh(part), weight};
        return w.op(OpType::MeshMorph, DataType::Mesh, args);
    };

    const Address cloth = d.image(TEX, TEX, AGES_CUSTOM_FORMAT_RGBA8, fabric(1, 3));
    const Address denim = d.image(TEX, TEX, AGES_CUSTOM_FORMAT_RGBA8, fabric(2, 2));
    const Address star = d.image(TEX, TEX, AGES_CUSTOM_FORMAT_L8, logo_mask());

    const Address plain_shirt = d.tint(cloth, shirt_colour);
    const Address logo_shirt = d.tint(plain_shirt, d.colour(0.85f, 0.62f, 0.05f), star, AGES_CUSTOMC_BLEND_BLEND);
    const Address shirt_texture = d.when(logo, logo_shirt, plain_shirt, DataType::Image);

    const MeshRemoveMaskArgs cut = {morph(shirt), d.when(sleeveless, d.mesh(sleeves), 0, DataType::Mesh), 1};
    const Address shirt_mesh = w.op(OpType::MeshRemoveMask, DataType::Mesh, cut);

    const SwitchCase cases[] = {{1, d.mesh(hair_short)}, {2, d.mesh(hair_crest)}, {3, d.mesh(hair_long)}};
    const std::vector<SwitchCase> case_list(cases, cases + 3);
    const Address hair = w.op_list(OpType::Switch, DataType::Mesh, SwitchArgs{hair_style, 0, 3}, case_list);

    /* Boots join the belt in one leather mesh; the armour is there or not. */
    const MeshMergeArgs leather_args = {morph(belt), d.mesh(boots)};
    const Address leather = w.op(OpType::MeshMerge, DataType::Mesh, leather_args);
    const Address gear_mesh = d.when(armour, morph(plates), 0, DataType::Mesh);

    const std::vector<Address> surfaces = {
        d.surface("skin", morph(skin), 1, {colour_value(skin_colour)}),
        d.surface("eyes", d.mesh(eyes), 2, {}),
        d.surface("shirt", shirt_mesh, 3, {texture_value(shirt_texture)}),
        d.surface("pants", morph(pants), 3, {texture_value(d.tint(denim, pants_colour))}),
        d.surface("hair", hair, 4, {colour_value(hair_colour)}),
        d.surface("leather", leather, 5, {}),
        d.surface("gear", gear_mesh, 6, {}),
    };
    const Address lod = w.op_list(OpType::LodNew, DataType::Lod, ListArgs{0, uint32_t(surfaces.size())}, surfaces);
    const Address component = w.op_list(OpType::ComponentNew, DataType::Component, ListArgs{ages_name_id("body"), 1},
                                        std::vector<Address>{lod});
    const Address root = w.op_list(OpType::ObjectNew, DataType::Object, ListArgs{0, 1}, std::vector<Address>{component});
    return w.finish(root, 1, size);
}

/* ---- checks ----------------------------------------------------------------- */
struct Built { uint32_t vertices, indices, surfaces, bones; float width; uint64_t shirt_hash; };

Built build(const ages_custom_api* api, ages_plugin_ctx* ctx, ages_custom_instance instance)
{
    ages_custom_build_desc desc = {};
    desc.size = sizeof(desc);
    desc.version = AGES_CUSTOM_BUILD_DESC_VERSION;
    ages_custom_build handle;
    CHECK(api->build_create(ctx, instance, &desc, &handle) == AGES_OK);
    ages_result result;
    do result = api->build_step(ctx, handle, 0, nullptr, nullptr); while (result == AGES_CUSTOM_PENDING);
    CHECK(result == AGES_OK);

    ages_custom_component_info component = {};
    component.size = sizeof(component);
    component.version = AGES_CUSTOM_COMPONENT_INFO_VERSION;
    CHECK(api->component_info(ctx, handle, 0, &component) == AGES_OK);
    ages_custom_lod_info lod = {};
    lod.size = sizeof(lod);
    lod.version = AGES_CUSTOM_LOD_INFO_VERSION;
    CHECK(api->lod_info(ctx, handle, 0, 0, &lod) == AGES_OK);

    std::vector<ages_vec3> positions(lod.vertex_count);
    std::vector<uint32_t> indices(lod.index_count);
    ages_custom_mesh_out out = {};
    out.size = sizeof(out);
    out.version = AGES_CUSTOM_MESH_OUT_VERSION;
    out.positions = {positions.data(), positions.size(), sizeof(ages_vec3), 0};
    out.indices = {indices.data(), indices.size(), sizeof(uint32_t), 0};
    CHECK(api->mesh_copy(ctx, handle, 0, 0, &out) == AGES_OK);

    Built b = {lod.vertex_count, lod.index_count, lod.surface_count, component.bone_count, 0.0f, 0};
    for (uint32_t i : indices) CHECK(i < lod.vertex_count);
    for (const ages_vec3& p : positions)
        if (p.y > 1.07f && p.y < 1.09f && std::fabs(p.x) > b.width && std::fabs(p.x) < 0.24f) b.width = std::fabs(p.x);
    for (uint32_t s = 0; s < lod.surface_count; ++s) {
        ages_custom_surface_info surface = {};
        surface.size = sizeof(surface);
        surface.version = AGES_CUSTOM_SURFACE_INFO_VERSION;
        CHECK(api->surface_info(ctx, handle, 0, 0, s, &surface) == AGES_OK);
        if (surface.name_id != ages_name_id("shirt")) continue;
        ages_custom_surface_value value;
        const ages_view view = {&value, 1, sizeof(value), 0};
        CHECK(surface.value_count == 1 && api->surface_values_copy(ctx, handle, 0, 0, s, &view) == AGES_OK);
        ages_custom_image_info image = {};
        image.size = sizeof(image);
        image.version = AGES_CUSTOM_IMAGE_INFO_VERSION;
        CHECK(api->image_info(ctx, handle, value.image_index, &image) == AGES_OK);
        CHECK(image.width == TEX && image.height == TEX);
        b.shirt_hash = image.content_hash;
    }
    CHECK(api->build_release(ctx, handle) == AGES_OK);
    return b;
}

} // namespace

int main(int argc, char** argv)
{
    TestHost host(4);
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(desc);
    const ages_custom_api* api = static_cast<const ages_custom_api*>(desc->api);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc->init(&host.api, &ctx) == AGES_OK);

    uint64_t size = 0;
    const std::vector<uint64_t> blob = make_model(&size);
    CHECK(api->model_register(ctx, 1, blob.data(), size, AGES_ASSET_REG_COPY) == AGES_OK);
    ages_custom_instance_desc instance_desc = {};
    instance_desc.size = sizeof(instance_desc);
    instance_desc.version = AGES_CUSTOM_INSTANCE_DESC_VERSION;
    instance_desc.model = 1;
    ages_custom_instance instance;
    CHECK(api->instance_create(ctx, &instance_desc, &instance) == AGES_OK);

    /* Parameter indices in the order make_model adds them. */
    enum { WEIGHT, SKIN, SHIRT, PANTS, HAIR_COLOUR, HAIR_STYLE, LOGO, ARMOUR, SLEEVELESS };
    auto set_int = [&](uint32_t param, int32_t type, int32_t i) {
        ages_custom_value v = {};
        v.type = type;
        v.i = i;
        CHECK(api->param_set(ctx, instance, param, &v) == AGES_OK);
    };
    auto set_weight = [&](float f) {
        ages_custom_value v = {};
        v.type = AGES_CUSTOM_PARAM_SCALAR;
        v.f[0] = f;
        CHECK(api->param_set(ctx, instance, WEIGHT, &v) == AGES_OK);
    };

    uint32_t combos = 0, hair_vertices[4] = {};
    for (int hair = 0; hair < 4; ++hair)
        for (int flags = 0; flags < 8; ++flags) {
            set_int(HAIR_STYLE, AGES_CUSTOM_PARAM_ENUM, hair);
            set_int(LOGO, AGES_CUSTOM_PARAM_BOOL, flags & 1);
            set_int(ARMOUR, AGES_CUSTOM_PARAM_BOOL, (flags >> 1) & 1);
            set_int(SLEEVELESS, AGES_CUSTOM_PARAM_BOOL, (flags >> 2) & 1);
            const Built b = build(api, ctx, instance);
            const uint32_t expected = 5u + (hair ? 1u : 0u) + uint32_t((flags >> 1) & 1);
            CHECK(b.surfaces == expected && b.bones == BONE_COUNT && b.indices % 3 == 0);
            if (flags == 0) hair_vertices[hair] = b.vertices;
            ++combos;
        }
    CHECK(hair_vertices[1] > hair_vertices[0] && hair_vertices[2] != hair_vertices[1] && hair_vertices[3] != hair_vertices[1]);

    set_int(HAIR_STYLE, AGES_CUSTOM_PARAM_ENUM, 1);
    set_int(LOGO, AGES_CUSTOM_PARAM_BOOL, 0);
    set_int(ARMOUR, AGES_CUSTOM_PARAM_BOOL, 0);
    set_int(SLEEVELESS, AGES_CUSTOM_PARAM_BOOL, 0);
    const Built plain = build(api, ctx, instance);
    set_int(LOGO, AGES_CUSTOM_PARAM_BOOL, 1);
    const Built with_logo = build(api, ctx, instance);
    CHECK(with_logo.shirt_hash != plain.shirt_hash && with_logo.vertices == plain.vertices);
    set_int(ARMOUR, AGES_CUSTOM_PARAM_BOOL, 1);
    CHECK(build(api, ctx, instance).vertices > with_logo.vertices);
    set_int(ARMOUR, AGES_CUSTOM_PARAM_BOOL, 0);
    set_int(SLEEVELESS, AGES_CUSTOM_PARAM_BOOL, 1);
    CHECK(build(api, ctx, instance).vertices < with_logo.vertices);
    set_weight(1.0f);
    CHECK(build(api, ctx, instance).width > plain.width * 1.3f);

    desc->shutdown(ctx);
    CHECK(host.live.load() == 0);
    if (argc > 1) {
        FILE* f = std::fopen(argv[1], "wb");
        CHECK(f && std::fwrite(blob.data(), 1, size, f) == size);
        std::fclose(f);
        std::printf("wrote %llu bytes to %s\n", static_cast<unsigned long long>(size), argv[1]);
    }
    std::printf("AGES-PASS custom demo character (%u combinations)\n", combos);
    return 0;
}
