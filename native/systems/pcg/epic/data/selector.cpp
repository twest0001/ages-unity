// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Metadata/PCGAttributePropertySelector.h,
//   Public/Metadata/Accessors/*, Private/Data/PCGBasePointData.cpp (property accessors)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/data/selector.hpp"

namespace ages {
namespace pcg {

namespace {

const char* const kProperties[PROP_COUNT] = {
    "Position", "Rotation", "Scale", "Transform", "Density", "BoundsMin", "BoundsMax", "Extents",
    "LocalCenter", "Color", "Steepness", "Seed", "Index", "LocalSize", "ScaledLocalSize"};
const char* const kExtractors[EX_COUNT] = {
    "X", "Y", "Z", "W", "R", "G", "B", "A", "Length", "SquaredLength", "Normalized", "Sum",
    "Min", "Max", "Forward", "Right", "Up", "Pitch", "Yaw", "Roll", "Position", "Rotation", "Scale"};

bool word_equals(const char* text, uint32_t length, const char* word)
{
    return strlen(word) == length && memcmp(text, word, length) == 0;
}
int32_t lookup(const char* const* table, int32_t count, const char* text, uint32_t length)
{
    for (int32_t i = 0; i < count; ++i)
        if (word_equals(text, length, table[i])) return i;
    return -1;
}
uint32_t segment_length(const char* p)
{
    uint32_t n = 0;
    while (p[n] && p[n] != '.') ++n;
    return n;
}
uint32_t name_id_n(const char* text, uint32_t length)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < length; ++i) {
        h ^= static_cast<uint8_t>(text[i]);
        h *= 16777619u;
    }
    return h;
}

}  // namespace

Selector selector_none()
{
    Selector s;
    memset(&s, 0, sizeof s);
    return s;
}
Selector selector_property(int32_t property)
{
    Selector s = selector_none();
    s.base = SEL_PROPERTY;
    s.property = property;
    return s;
}
Selector selector_attribute(uint32_t name_id, int32_t domain)
{
    Selector s = selector_none();
    s.base = SEL_ATTRIBUTE;
    s.name_id = name_id;
    s.domain = domain;
    return s;
}

bool selector_parse(const char* text, Selector* out, const char** name, uint32_t* name_length)
{
    *out = selector_none();
    if (!text || !*text) return false;
    Selector s = selector_none();
    const char* p = text;
    uint32_t n = segment_length(p);
    bool domain_given = false;
    if (word_equals(p, n, "@Data") || word_equals(p, n, "@Elements") || word_equals(p, n, "@Points")) {
        s.domain = word_equals(p, n, "@Data") ? AGES_PCG_DOMAIN_DATA : AGES_PCG_DOMAIN_ELEMENTS;
        domain_given = true;
        p += n;
        if (*p != '.') return false;
        ++p;
        n = segment_length(p);
    }
    if (n == 0) return false;
    if (word_equals(p, n, "@Last")) {
        s.base = SEL_LAST;
    } else if (word_equals(p, n, "@Source")) {
        s.base = SEL_SOURCE;
    } else if (p[0] == '$') {
        const int32_t prop = lookup(kProperties, PROP_COUNT, p + 1, n - 1);
        if (prop < 0 || (domain_given && s.domain == AGES_PCG_DOMAIN_DATA)) return false;
        s.base = SEL_PROPERTY;
        s.property = prop;
    } else {
        for (uint32_t i = 0; i < n; ++i)
            if (p[i] == '@' || p[i] == '$') return false;
        s.base = SEL_ATTRIBUTE;
        s.name_id = name_id_n(p, n);
        if (name) *name = p;
        if (name_length) *name_length = n;
    }
    p += n;
    while (*p == '.') {
        ++p;
        n = segment_length(p);
        const int32_t ex = lookup(kExtractors, EX_COUNT, p, n);
        if (ex < 0 || s.extractor_count == kMaxExtractors) return false;
        s.extractors[s.extractor_count++] = static_cast<uint8_t>(ex);
        p += n;
    }
    if (*p) return false;
    *out = s;
    return true;
}

Selector selector_resolve(const Selector& sel, const Selector& last, const Selector* source)
{
    if (sel.base != SEL_LAST && sel.base != SEL_SOURCE) return sel;
    Selector base;
    if (sel.base == SEL_SOURCE && source) {
        base = selector_resolve(*source, last, nullptr);
    } else {
        base = last.valid() ? last : selector_property(PROP_DENSITY);
    }
    for (uint32_t i = 0; i < sel.extractor_count && base.extractor_count < kMaxExtractors; ++i)
        base.extractors[base.extractor_count++] = sel.extractors[i];
    return base;
}

namespace {

bool has_components(int32_t type)
{
    return attr_type_vector(type) || type == AGES_PCG_ATTR_QUAT;
}
uint32_t component_count(int32_t type) { return type == AGES_PCG_ATTR_QUAT ? 4 : attr_vector_width(type); }

bool read_property(const AccessTarget& t, int32_t property, uint32_t row, Value* out)
{
    const PointArray* p = t.points;
    if (!p) return false;
    if (property == PROP_INDEX) {
        *out = value_i32(int32_t(row));
        return true;
    }
    if (row >= p->size()) return false;
    const Vec3 lo = p->bounds_min.get(row), hi = p->bounds_max.get(row);
    switch (property) {
    case PROP_POSITION: *out = value_vec3(p->transform.get(row).pos); return true;
    case PROP_ROTATION: *out = value_quat(p->transform.get(row).rot); return true;
    case PROP_SCALE: *out = value_vec3(p->transform.get(row).scale); return true;
    case PROP_TRANSFORM: *out = value_transform(p->transform.get(row)); return true;
    case PROP_DENSITY: *out = value_f32(p->density.get(row)); return true;
    case PROP_BOUNDS_MIN: *out = value_vec3(lo); return true;
    case PROP_BOUNDS_MAX: *out = value_vec3(hi); return true;
    case PROP_EXTENTS: *out = value_vec3((hi - lo) * 0.5); return true;
    case PROP_LOCAL_CENTER: *out = value_vec3((hi + lo) * 0.5); return true;
    case PROP_COLOR: *out = value_vec(AGES_PCG_ATTR_VEC4, p->color.get(row)); return true;
    case PROP_STEEPNESS: *out = value_f32(p->steepness.get(row)); return true;
    case PROP_SEED: *out = value_i32(p->seed.get(row)); return true;
    case PROP_LOCAL_SIZE: *out = value_vec3(hi - lo); return true;
    case PROP_SCALED_LOCAL_SIZE: *out = value_vec3((hi - lo) * p->transform.get(row).scale); return true;
    default: return false;
    }
}

bool apply_extractor(const Frame& frame, uint8_t ex, const Value& in, Value* out)
{
    const int32_t type = in.type;
    switch (ex) {
    case EX_X: case EX_Y: case EX_Z: case EX_W:
    case EX_R: case EX_G: case EX_B: case EX_A: {
        const uint32_t i = ex >= EX_R ? uint32_t(ex - EX_R) : uint32_t(ex - EX_X);
        if (!has_components(type) || i >= component_count(type)) return false;
        *out = value_f64(in.d[i]);
        return true;
    }
    case EX_LENGTH: case EX_SQUARED_LENGTH: case EX_SUM: case EX_MIN: case EX_MAX: case EX_NORMALIZED: {
        if (!attr_type_vector(type)) return false;
        const uint32_t n = attr_vector_width(type);
        double sq = 0, sum = 0, lo = in.d[0], hi = in.d[0];
        for (uint32_t i = 0; i < n; ++i) {
            sq += in.d[i] * in.d[i];
            sum += in.d[i];
            lo = dmin(lo, in.d[i]);
            hi = dmax(hi, in.d[i]);
        }
        if (ex == EX_NORMALIZED) {
            Value v = in;
            const double inv = sq > kSmall ? 1.0 / dsqrt(sq) : 0.0;
            for (uint32_t i = 0; i < n; ++i) v.d[i] *= inv;
            *out = v;
            return true;
        }
        *out = value_f64(ex == EX_LENGTH ? dsqrt(sq) : ex == EX_SQUARED_LENGTH ? sq : ex == EX_SUM ? sum : ex == EX_MIN ? lo : hi);
        return true;
    }
    case EX_FORWARD: case EX_RIGHT: case EX_UP: case EX_PITCH: case EX_YAW: case EX_ROLL: {
        Quat q;
        if (type == AGES_PCG_ATTR_QUAT || type == AGES_PCG_ATTR_TRANSFORM) {
            q = Quat{in.d[0], in.d[1], in.d[2], in.d[3]};
        } else if (type == AGES_PCG_ATTR_EULER) {
            q = frame.to_h(qfrom_euler(v3(in.d[0], in.d[1], in.d[2])));
        } else {
            return false;
        }
        if (ex == EX_FORWARD) *out = value_vec3(qrotate(q, frame.f));
        else if (ex == EX_RIGHT) *out = value_vec3(qrotate(q, frame.r));
        else if (ex == EX_UP) *out = value_vec3(qrotate(q, frame.u));
        else {
            const Vec3 e = type == AGES_PCG_ATTR_EULER ? v3(in.d[0], in.d[1], in.d[2]) : qto_euler(frame.to_c(q));
            *out = value_f64(ex == EX_PITCH ? e.x : ex == EX_YAW ? e.y : e.z);
        }
        return true;
    }
    case EX_POSITION: case EX_ROTATION: case EX_SCALE: {
        if (type != AGES_PCG_ATTR_TRANSFORM) return false;
        if (ex == EX_POSITION) *out = value_vec3(v3(in.d[4], in.d[5], in.d[6]));
        else if (ex == EX_SCALE) *out = value_vec3(v3(in.d[7], in.d[8], in.d[9]));
        else *out = value_quat(Quat{in.d[0], in.d[1], in.d[2], in.d[3]});
        return true;
    }
    default: return false;
    }
}

// Replaces the part of `base` that extractors [i, n) name with `value`.
bool apply_set(const Frame& frame, const Selector& sel, uint32_t i, Value* base, const Value& value)
{
    if (i == sel.extractor_count) return value_convert(value, base->type, frame, base);
    const uint8_t ex = sel.extractors[i];
    const int32_t type = base->type;
    if (ex <= EX_A) {
        const uint32_t c = ex >= EX_R ? uint32_t(ex - EX_R) : uint32_t(ex - EX_X);
        if (!has_components(type) || c >= component_count(type) || i + 1 != sel.extractor_count) return false;
        Value n;
        if (!value_convert(value, AGES_PCG_ATTR_F64, frame, &n)) return false;
        base->d[c] = n.d[0];
        return true;
    }
    if (ex >= EX_PITCH && ex <= EX_ROLL) {
        if (i + 1 != sel.extractor_count) return false;
        Value n;
        if (!value_convert(value, AGES_PCG_ATTR_F64, frame, &n)) return false;
        const bool euler = type == AGES_PCG_ATTR_EULER;
        if (!euler && type != AGES_PCG_ATTR_QUAT && type != AGES_PCG_ATTR_TRANSFORM) return false;
        Vec3 e = euler ? v3(base->d[0], base->d[1], base->d[2])
                       : qto_euler(frame.to_c(Quat{base->d[0], base->d[1], base->d[2], base->d[3]}));
        at(e, ex - EX_PITCH) = n.d[0];
        if (euler) {
            base->d[0] = e.x;
            base->d[1] = e.y;
            base->d[2] = e.z;
        } else {
            const Quat q = frame.to_h(qfrom_euler(e));
            base->d[0] = q.x;
            base->d[1] = q.y;
            base->d[2] = q.z;
            base->d[3] = q.w;
        }
        return true;
    }
    if (ex >= EX_POSITION) {
        Value part;
        if (!apply_extractor(frame, ex, *base, &part) || !apply_set(frame, sel, i + 1, &part, value)) return false;
        const int at_index = ex == EX_POSITION ? 4 : ex == EX_SCALE ? 7 : 0;
        const int width = ex == EX_ROTATION ? 4 : 3;
        for (int c = 0; c < width; ++c) base->d[at_index + c] = part.d[c];
        return true;
    }
    return false;
}

bool read_base(const AccessTarget& t, const Selector& s, uint32_t row, Value* out)
{
    if (s.base == SEL_PROPERTY) return read_property(t, s.property, row, out);
    if (s.base != SEL_ATTRIBUTE) return false;
    const AttrTable* table = s.domain == AGES_PCG_DOMAIN_DATA ? t.data : t.elements;
    if (!table) return false;
    const int32_t col = table->find(s.name_id);
    if (col < 0) return false;
    *out = table->get(col, s.domain == AGES_PCG_DOMAIN_DATA ? 0 : row);
    return true;
}

bool write_property(const AccessTarget& t, int32_t property, uint32_t row, const Value& value)
{
    PointArray* p = t.points;
    if (!p || row >= p->size()) return false;
    const Frame& frame = *t.frame;
    const uint32_t n = p->size();
    Value v;
    switch (property) {
    case PROP_POSITION: case PROP_SCALE: case PROP_ROTATION: case PROP_TRANSFORM: {
        Xform x = p->transform.get(row);
        if (property == PROP_TRANSFORM) {
            if (!value_convert(value, AGES_PCG_ATTR_TRANSFORM, frame, &v)) return false;
            memcpy(&x, v.d, sizeof x);
        } else if (property == PROP_ROTATION) {
            if (!value_convert(value, AGES_PCG_ATTR_QUAT, frame, &v)) return false;
            x.rot = Quat{v.d[0], v.d[1], v.d[2], v.d[3]};
        } else {
            if (!value_convert(value, AGES_PCG_ATTR_VEC3, frame, &v)) return false;
            (property == PROP_POSITION ? x.pos : x.scale) = v3(v.d[0], v.d[1], v.d[2]);
        }
        return p->transform.set(row, x, n);
    }
    case PROP_DENSITY: case PROP_STEEPNESS:
        if (!value_convert(value, AGES_PCG_ATTR_F32, frame, &v)) return false;
        return (property == PROP_DENSITY ? p->density : p->steepness).set(row, static_cast<float>(v.d[0]), n);
    case PROP_SEED:
        if (!value_convert(value, AGES_PCG_ATTR_I32, frame, &v)) return false;
        return p->seed.set(row, static_cast<int32_t>(v.i), n);
    case PROP_COLOR:
        if (!value_convert(value, AGES_PCG_ATTR_VEC4, frame, &v)) return false;
        return p->color.set(row, Vec4{v.d[0], v.d[1], v.d[2], v.d[3]}, n);
    case PROP_BOUNDS_MIN: case PROP_BOUNDS_MAX: case PROP_EXTENTS: case PROP_LOCAL_CENTER: {
        if (!value_convert(value, AGES_PCG_ATTR_VEC3, frame, &v)) return false;
        const Vec3 in = v3(v.d[0], v.d[1], v.d[2]);
        Vec3 lo = p->bounds_min.get(row), hi = p->bounds_max.get(row);
        if (property == PROP_BOUNDS_MIN) lo = in;
        else if (property == PROP_BOUNDS_MAX) hi = in;
        else if (property == PROP_EXTENTS) {
            const Vec3 c = (hi + lo) * 0.5;
            lo = c - in;
            hi = c + in;
        } else {
            const Vec3 e = (hi - lo) * 0.5;
            lo = in - e;
            hi = in + e;
        }
        return p->bounds_min.set(row, lo, n) && p->bounds_max.set(row, hi, n);
    }
    default: return false;  // Index and sizes are read-only
    }
}

}  // namespace

bool selector_read(const AccessTarget& t, const Selector& s, uint32_t row, Value* out)
{
    Value v;
    if (!read_base(t, s, row, &v)) return false;
    for (uint32_t i = 0; i < s.extractor_count; ++i) {
        Value next;
        if (!apply_extractor(*t.frame, s.extractors[i], v, &next)) return false;
        v = next;
    }
    *out = v;
    return true;
}

int32_t selector_type(const AccessTarget& t, const Selector& s)
{
    // Types are those of a default value pushed through the extractors, so empty
    // data still answers.
    Value v;
    if (s.base == SEL_PROPERTY) {
        if (!t.points) return 0;
        static const int32_t kTypes[PROP_COUNT] = {
            AGES_PCG_ATTR_VEC3, AGES_PCG_ATTR_QUAT, AGES_PCG_ATTR_VEC3, AGES_PCG_ATTR_TRANSFORM, AGES_PCG_ATTR_F32,
            AGES_PCG_ATTR_VEC3, AGES_PCG_ATTR_VEC3, AGES_PCG_ATTR_VEC3, AGES_PCG_ATTR_VEC3, AGES_PCG_ATTR_VEC4,
            AGES_PCG_ATTR_F32, AGES_PCG_ATTR_I32, AGES_PCG_ATTR_I32, AGES_PCG_ATTR_VEC3, AGES_PCG_ATTR_VEC3};
        v = value_default(kTypes[s.property]);
    } else if (s.base == SEL_ATTRIBUTE) {
        const AttrTable* table = s.domain == AGES_PCG_DOMAIN_DATA ? t.data : t.elements;
        const int32_t col = table ? table->find(s.name_id) : -1;
        if (col < 0) return 0;
        v = value_default(table->column(uint32_t(col)).type);
    } else {
        return 0;
    }
    for (uint32_t i = 0; i < s.extractor_count; ++i) {
        Value next;
        if (!apply_extractor(*t.frame, s.extractors[i], v, &next)) return 0;
        v = next;
    }
    return v.type;
}

bool selector_prepare(const AccessTarget& t, const Selector& s, int32_t type)
{
    if (s.base == SEL_PROPERTY) return t.points != nullptr;
    if (s.base != SEL_ATTRIBUTE) return false;
    AttrTable* table = s.domain == AGES_PCG_DOMAIN_DATA ? t.data : t.elements;
    if (!table) return false;
    if (s.extractor_count) return table->find(s.name_id) >= 0;
    return table->ensure(s.name_id, type, *t.frame) >= 0;
}

bool selector_write(const AccessTarget& t, const Selector& s, uint32_t row, const Value& value)
{
    if (s.extractor_count) {
        Selector base = s;
        base.extractor_count = 0;
        Value whole;
        if (!read_base(t, base, row, &whole)) return false;
        if (!apply_set(*t.frame, s, 0, &whole, value)) return false;
        return selector_write(t, base, row, whole);
    }
    if (s.base == SEL_PROPERTY) return write_property(t, s.property, row, value);
    if (s.base != SEL_ATTRIBUTE) return false;
    AttrTable* table = s.domain == AGES_PCG_DOMAIN_DATA ? t.data : t.elements;
    if (!table) return false;
    int32_t col = table->find(s.name_id);
    if (col < 0) col = table->create(s.name_id, value.type, value_default(value.type));
    if (col < 0) return false;
    return table->set(col, s.domain == AGES_PCG_DOMAIN_DATA ? 0 : row, value, *t.frame);
}

}  // namespace pcg
}  // namespace ages
