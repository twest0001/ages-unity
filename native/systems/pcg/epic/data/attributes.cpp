// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Metadata/PCGMetadata.h, PCGMetadataCommon.h,
//   Public/Metadata/Accessors/*, Public/Metadata/PCGMetadataAttributeTraits.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/data/attributes.hpp"

#include "ages/core/blob.hpp"

namespace ages {
namespace pcg {

struct AttrBuffer {
    uint32_t refs;
    uint32_t count;
    uint32_t capacity;
    uint32_t stride;
    uint8_t* data() { return reinterpret_cast<uint8_t*>(this + 1); }
    const uint8_t* data() const { return reinterpret_cast<const uint8_t*>(this + 1); }
};

namespace {

Value value_zero(int32_t type)
{
    Value v;
    memset(&v, 0, sizeof v);
    v.type = type;
    return v;
}

AttrBuffer* buffer_new(const ages::Host& host, uint32_t count, uint32_t capacity, uint32_t stride)
{
    if (capacity < count) capacity = count;
    if (capacity == 0) capacity = 1;
    void* mem = host.alloc_bytes(sizeof(AttrBuffer) + uint64_t(capacity) * stride, 16, AGES_MEM_GENERAL);
    if (!mem) return nullptr;
    AttrBuffer* b = static_cast<AttrBuffer*>(mem);
    b->refs = 1;
    b->count = count;
    b->capacity = capacity;
    b->stride = stride;
    return b;
}

// Buffers are shared between data read by concurrent tasks.
void buffer_retain(AttrBuffer* b) { __atomic_add_fetch(&b->refs, 1u, __ATOMIC_RELAXED); }
void buffer_release(const ages::Host& host, AttrBuffer* b)
{
    if (b && __atomic_sub_fetch(&b->refs, 1u, __ATOMIC_ACQ_REL) == 0) host.free(b);
}

}  // namespace

Value value_default(int32_t type)
{
    Value v = value_zero(type);
    if (type == AGES_PCG_ATTR_QUAT) v.d[3] = 1.0;
    if (type == AGES_PCG_ATTR_TRANSFORM) v = value_transform(xform_identity());
    return v;
}
Value value_f64(double x)
{
    Value v = value_zero(AGES_PCG_ATTR_F64);
    v.d[0] = x;
    return v;
}
Value value_f32(float x)
{
    Value v = value_zero(AGES_PCG_ATTR_F32);
    v.d[0] = x;
    return v;
}
Value value_i32(int32_t x)
{
    Value v = value_zero(AGES_PCG_ATTR_I32);
    v.i = x;
    return v;
}
Value value_i64(int64_t x)
{
    Value v = value_zero(AGES_PCG_ATTR_I64);
    v.i = x;
    return v;
}
Value value_bool(bool x)
{
    Value v = value_zero(AGES_PCG_ATTR_BOOL);
    v.i = x ? 1 : 0;
    return v;
}
Value value_name(uint32_t x)
{
    Value v = value_zero(AGES_PCG_ATTR_NAME);
    v.u = x;
    return v;
}
Value value_asset(uint64_t x)
{
    Value v = value_zero(AGES_PCG_ATTR_ASSET);
    v.u = x;
    return v;
}
Value value_vec(int32_t type, Vec4 in)
{
    Value v = value_zero(type);
    v.d[0] = in.x;
    v.d[1] = in.y;
    v.d[2] = in.z;
    v.d[3] = in.w;
    return v;
}
Value value_vec3(Vec3 in) { return value_vec(AGES_PCG_ATTR_VEC3, Vec4{in.x, in.y, in.z, 0}); }
Value value_quat(Quat q) { return value_vec(AGES_PCG_ATTR_QUAT, Vec4{q.x, q.y, q.z, q.w}); }
Value value_transform(const Xform& t)
{
    Value v = value_zero(AGES_PCG_ATTR_TRANSFORM);
    memcpy(v.d, &t, sizeof t);
    return v;
}

bool attr_type_valid(int32_t t) { return t >= AGES_PCG_ATTR_F32 && t <= AGES_PCG_ATTR_ASSET; }
bool attr_type_numeric(int32_t t)
{
    return t == AGES_PCG_ATTR_F32 || t == AGES_PCG_ATTR_F64 || t == AGES_PCG_ATTR_I32 || t == AGES_PCG_ATTR_I64 ||
           t == AGES_PCG_ATTR_BOOL;
}
uint32_t attr_vector_width(int32_t t)
{
    switch (t) {
    case AGES_PCG_ATTR_VEC2: return 2;
    case AGES_PCG_ATTR_VEC3:
    case AGES_PCG_ATTR_EULER: return 3;
    case AGES_PCG_ATTR_VEC4: return 4;
    default: return 0;
    }
}
bool attr_type_vector(int32_t t) { return attr_vector_width(t) != 0; }
uint32_t attr_type_size(int32_t t)
{
    switch (t) {
    case AGES_PCG_ATTR_F32:
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_BOOL:
    case AGES_PCG_ATTR_NAME:
    case AGES_PCG_ATTR_STRING: return 4;
    case AGES_PCG_ATTR_F64:
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_ASSET: return 8;
    case AGES_PCG_ATTR_VEC2: return 16;
    case AGES_PCG_ATTR_VEC3:
    case AGES_PCG_ATTR_EULER: return 24;
    case AGES_PCG_ATTR_VEC4:
    case AGES_PCG_ATTR_QUAT: return 32;
    case AGES_PCG_ATTR_TRANSFORM: return 80;
    default: return 0;
    }
}

namespace {
int numeric_rank(int32_t t)
{
    switch (t) {
    case AGES_PCG_ATTR_BOOL: return 1;
    case AGES_PCG_ATTR_I32: return 2;
    case AGES_PCG_ATTR_I64: return 3;
    case AGES_PCG_ATTR_F32: return 4;
    case AGES_PCG_ATTR_F64: return 5;
    default: return 0;
    }
}
}  // namespace

bool attr_can_broaden(int32_t from, int32_t to)
{
    if (from == to) return true;
    if (numeric_rank(from) && numeric_rank(to)) return numeric_rank(from) < numeric_rank(to);
    if (from == AGES_PCG_ATTR_VEC2) return to == AGES_PCG_ATTR_VEC3 || to == AGES_PCG_ATTR_VEC4;
    if (from == AGES_PCG_ATTR_VEC3) return to == AGES_PCG_ATTR_VEC4;
    if (from == AGES_PCG_ATTR_EULER) return to == AGES_PCG_ATTR_QUAT;
    if (from == AGES_PCG_ATTR_QUAT) return to == AGES_PCG_ATTR_EULER;
    return false;
}

int32_t attr_common_type(int32_t a, int32_t b)
{
    if (a == b) return a;
    // A scalar combines with a vector by splatting.
    if (attr_type_numeric(a) && attr_type_vector(b)) return b;
    if (attr_type_numeric(b) && attr_type_vector(a)) return a;
    if (attr_can_broaden(a, b)) return b;
    if (attr_can_broaden(b, a)) return a;
    return 0;
}

double value_number(const Value& v)
{
    switch (v.type) {
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_BOOL: return static_cast<double>(v.i);
    case AGES_PCG_ATTR_NAME:
    case AGES_PCG_ATTR_STRING:
    case AGES_PCG_ATTR_ASSET: return static_cast<double>(v.u);
    default: return v.d[0];
    }
}

bool value_convert(const Value& in, int32_t to, const Frame& frame, Value* out)
{
    const int32_t from = in.type;
    if (from == to) {
        *out = in;
        return true;
    }
    if (attr_type_numeric(from)) {
        const double n = value_number(in);
        switch (to) {
        case AGES_PCG_ATTR_F32: *out = value_f32(static_cast<float>(n)); return true;
        case AGES_PCG_ATTR_F64: *out = value_f64(n); return true;
        case AGES_PCG_ATTR_I32:
            *out = value_i32(from == AGES_PCG_ATTR_I64 ? static_cast<int32_t>(in.i) : to_i32(n));
            return true;
        case AGES_PCG_ATTR_I64: *out = value_i64(attr_type_numeric(from) && numeric_rank(from) <= 3 ? in.i : to_i64(n)); return true;
        case AGES_PCG_ATTR_BOOL: *out = value_bool(n != 0); return true;
        case AGES_PCG_ATTR_VEC2:
        case AGES_PCG_ATTR_VEC3:
        case AGES_PCG_ATTR_VEC4:
        case AGES_PCG_ATTR_EULER: *out = value_vec(to, Vec4{n, n, n, n}); return true;
        default: return false;
        }
    }
    if (attr_type_vector(from) && from != AGES_PCG_ATTR_EULER) {
        if (to == AGES_PCG_ATTR_VEC2 || to == AGES_PCG_ATTR_VEC3 || to == AGES_PCG_ATTR_VEC4 || to == AGES_PCG_ATTR_EULER) {
            Value v = value_zero(to);
            const uint32_t n = attr_vector_width(from) < attr_vector_width(to) ? attr_vector_width(from) : attr_vector_width(to);
            for (uint32_t i = 0; i < n; ++i) v.d[i] = in.d[i];
            *out = v;
            return true;
        }
        if (attr_type_numeric(to)) return value_convert(value_f64(in.d[0]), to, frame, out);
        return false;
    }
    if (from == AGES_PCG_ATTR_EULER) {
        if (to == AGES_PCG_ATTR_QUAT) {
            *out = value_quat(frame.to_h(qfrom_euler(v3(in.d[0], in.d[1], in.d[2]))));
            return true;
        }
        if (to == AGES_PCG_ATTR_VEC3 || to == AGES_PCG_ATTR_VEC4) {
            *out = value_vec(to, Vec4{in.d[0], in.d[1], in.d[2], 0});
            return true;
        }
        return false;
    }
    if (from == AGES_PCG_ATTR_QUAT) {
        const Quat q = Quat{in.d[0], in.d[1], in.d[2], in.d[3]};
        if (to == AGES_PCG_ATTR_EULER) {
            const Vec3 e = qto_euler(frame.to_c(q));
            *out = value_vec(AGES_PCG_ATTR_EULER, Vec4{e.x, e.y, e.z, 0});
            return true;
        }
        if (to == AGES_PCG_ATTR_TRANSFORM) {
            *out = value_transform(xform(q, v3(0, 0, 0), v3(1, 1, 1)));
            return true;
        }
        return false;
    }
    return false;
}

void value_store(const Value& v, void* out)
{
    switch (v.type) {
    case AGES_PCG_ATTR_F32: {
        const float f = static_cast<float>(v.d[0]);
        memcpy(out, &f, 4);
        break;
    }
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_BOOL: {
        const int32_t i = static_cast<int32_t>(v.i);
        memcpy(out, &i, 4);
        break;
    }
    case AGES_PCG_ATTR_NAME:
    case AGES_PCG_ATTR_STRING: {
        const uint32_t u = static_cast<uint32_t>(v.u);
        memcpy(out, &u, 4);
        break;
    }
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_ASSET: memcpy(out, &v.i, 8); break;
    default: memcpy(out, v.d, attr_type_size(v.type)); break;
    }
}

Value value_load(int32_t type, const void* in)
{
    Value v = value_zero(type);
    switch (type) {
    case AGES_PCG_ATTR_F32: {
        float f;
        memcpy(&f, in, 4);
        v.d[0] = f;
        break;
    }
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_BOOL: {
        int32_t i;
        memcpy(&i, in, 4);
        v.i = i;
        break;
    }
    case AGES_PCG_ATTR_NAME:
    case AGES_PCG_ATTR_STRING: {
        uint32_t u;
        memcpy(&u, in, 4);
        v.u = u;
        break;
    }
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_ASSET: memcpy(&v.i, in, 8); break;
    default: memcpy(v.d, in, attr_type_size(type)); break;
    }
    return v;
}

int value_compare(const Value& a, const Value& b)
{
    switch (a.type) {
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_BOOL: return a.i < b.i ? -1 : (a.i > b.i ? 1 : 0);
    case AGES_PCG_ATTR_NAME:
    case AGES_PCG_ATTR_STRING:
    case AGES_PCG_ATTR_ASSET: return a.u < b.u ? -1 : (a.u > b.u ? 1 : 0);
    default: {
        const uint32_t n = attr_type_size(a.type) == 4 ? 1 : attr_type_size(a.type) / 8;
        for (uint32_t i = 0; i < n; ++i) {
            if (a.d[i] < b.d[i]) return -1;
            if (a.d[i] > b.d[i]) return 1;
        }
        return 0;
    }
    }
}

bool value_equal(const Value& a, const Value& b)
{
    if (a.type != b.type) return false;
    switch (a.type) {
    case AGES_PCG_ATTR_F32:
    case AGES_PCG_ATTR_F64: return dabs(a.d[0] - b.d[0]) <= kSmall;
    default: break;
    }
    if (attr_type_vector(a.type) || a.type == AGES_PCG_ATTR_QUAT || a.type == AGES_PCG_ATTR_TRANSFORM) {
        const uint32_t n = attr_type_size(a.type) / 8;
        for (uint32_t i = 0; i < n; ++i)
            if (dabs(a.d[i] - b.d[i]) > kSmall) return false;
        return true;
    }
    return value_compare(a, b) == 0;
}

/* ---- table ------------------------------------------------------------------ */
void AttrTable::init(ages::Host host)
{
    clear();
    host_ = host;
    columns_.init(host, AGES_MEM_GENERAL);
}

void AttrTable::clear()
{
    for (uint32_t i = 0; i < columns_.size(); ++i) buffer_release(host_, columns_[i].buffer);
    columns_.clear();
    rows_ = 0;
}

int32_t AttrTable::find(uint32_t name_id) const
{
    for (uint32_t i = 0; i < columns_.size(); ++i)
        if (columns_[i].name_id == name_id) return int32_t(i);
    return -1;
}

bool AttrTable::is_single(int32_t col) const { return columns_[col].buffer->count == 1; }

bool AttrTable::set_rows(uint32_t rows)
{
    for (uint32_t c = 0; c < columns_.size(); ++c) {
        AttrBuffer* b = columns_[c].buffer;
        if (b->count == 1 || b->count == rows) continue;
        if (!make_writable(int32_t(c), true)) return false;
        b = columns_[c].buffer;
        if (rows > b->capacity) {
            uint32_t cap = b->capacity < 8 ? 8 : b->capacity * 2;
            if (cap < rows) cap = rows;
            AttrBuffer* bigger = buffer_new(host_, b->count, cap, b->stride);
            if (!bigger) return false;
            memcpy(bigger->data(), b->data(), size_t(b->count) * b->stride);
            buffer_release(host_, b);
            columns_[c].buffer = b = bigger;
        }
        const Value fill = value_default(columns_[c].type);
        for (uint32_t i = b->count; i < rows; ++i) value_store(fill, b->data() + size_t(i) * b->stride);
        b->count = rows == 0 ? 1 : rows;
    }
    rows_ = rows;
    return true;
}

int32_t AttrTable::create(uint32_t name_id, int32_t type, const Value& fill)
{
    if (!attr_type_valid(type)) return -1;
    AttrBuffer* b = buffer_new(host_, 1, 1, attr_type_size(type));
    if (!b) return -1;
    Value v = fill.type == type ? fill : value_default(type);
    value_store(v, b->data());
    const int32_t at = find(name_id);
    if (at >= 0) {
        buffer_release(host_, columns_[at].buffer);
        columns_[at].type = type;
        columns_[at].buffer = b;
        return at;
    }
    if (!columns_.push(AttrColumn{name_id, type, b})) {
        buffer_release(host_, b);
        return -1;
    }
    return int32_t(columns_.size() - 1);
}

int32_t AttrTable::ensure(uint32_t name_id, int32_t type, const Frame& frame)
{
    const int32_t at = find(name_id);
    if (at < 0) return create(name_id, type, value_default(type));
    if (columns_[at].type == type) return at;
    const AttrColumn old = columns_[at];
    const uint32_t n = old.buffer->count;
    AttrBuffer* b = buffer_new(host_, n, n, attr_type_size(type));
    if (!b) return -1;
    for (uint32_t i = 0; i < n; ++i) {
        Value out = value_default(type);
        value_convert(value_load(old.type, old.buffer->data() + size_t(i) * old.buffer->stride), type, frame, &out);
        value_store(out, b->data() + size_t(i) * b->stride);
    }
    buffer_release(host_, old.buffer);
    columns_[at].type = type;
    columns_[at].buffer = b;
    return at;
}

void AttrTable::remove(uint32_t name_id)
{
    const int32_t at = find(name_id);
    if (at < 0) return;
    buffer_release(host_, columns_[at].buffer);
    columns_.remove_at(uint32_t(at));
}

Value AttrTable::get(int32_t col, uint32_t row) const
{
    const AttrColumn& c = columns_[col];
    const AttrBuffer* b = c.buffer;
    const uint32_t at = row < b->count ? row : 0;
    return value_load(c.type, b->data() + size_t(at) * b->stride);
}

bool AttrTable::make_writable(int32_t col, bool materialize)
{
    AttrBuffer* b = columns_[col].buffer;
    const uint32_t count = (materialize && b->count == 1 && rows_ > 1) ? rows_ : b->count;
    if (count == b->count && __atomic_load_n(&b->refs, __ATOMIC_ACQUIRE) == 1) return true;
    AttrBuffer* copy = buffer_new(host_, count, count, b->stride);
    if (!copy) return false;
    for (uint32_t i = 0; i < count; ++i)
        memcpy(copy->data() + size_t(i) * b->stride, b->data() + size_t(i < b->count ? i : 0) * b->stride, b->stride);
    buffer_release(host_, b);
    columns_[col].buffer = copy;
    return true;
}

bool AttrTable::set(int32_t col, uint32_t row, const Value& value, const Frame& frame)
{
    if (col < 0 || row >= (rows_ ? rows_ : 1)) return false;
    Value v;
    if (!value_convert(value, columns_[col].type, frame, &v)) return false;
    AttrBuffer* b = columns_[col].buffer;
    uint8_t bytes[sizeof(Xform)];
    value_store(v, bytes);
    if (b->count == 1) {
        if (memcmp(bytes, b->data(), b->stride) == 0) return true;
        if (rows_ <= 1) {
            if (!make_writable(col, false)) return false;
            memcpy(columns_[col].buffer->data(), bytes, columns_[col].buffer->stride);
            return true;
        }
    }
    if (!make_writable(col, true)) return false;
    b = columns_[col].buffer;
    memcpy(b->data() + size_t(row) * b->stride, bytes, b->stride);
    return true;
}

bool AttrTable::set_all(int32_t col, const Value& value, const Frame& frame)
{
    if (col < 0) return false;
    Value v;
    if (!value_convert(value, columns_[col].type, frame, &v)) return false;
    AttrBuffer* b = buffer_new(host_, 1, 1, columns_[col].buffer->stride);
    if (!b) return false;
    value_store(v, b->data());
    buffer_release(host_, columns_[col].buffer);
    columns_[col].buffer = b;
    return true;
}

bool AttrTable::share_from(const AttrTable& src)
{
    clear();
    if (!columns_.reserve(src.columns_.size())) return false;
    for (uint32_t i = 0; i < src.columns_.size(); ++i) {
        buffer_retain(src.columns_[i].buffer);
        columns_.push(src.columns_[i]);
    }
    rows_ = src.rows_;
    return true;
}

bool AttrTable::gather_from(const AttrTable& src, const uint32_t* indices, uint32_t n)
{
    clear();
    rows_ = n;
    for (uint32_t c = 0; c < src.columns_.size(); ++c) {
        const AttrColumn& s = src.columns_[c];
        AttrBuffer* b = s.buffer;
        if (b->count == 1) {
            buffer_retain(b);
        } else {
            AttrBuffer* out = buffer_new(host_, n ? n : 1, n, b->stride);
            if (!out) return false;
            for (uint32_t i = 0; i < n; ++i)
                memcpy(out->data() + size_t(i) * b->stride,
                       b->data() + size_t(indices[i] < b->count ? indices[i] : 0) * b->stride, b->stride);
            if (n == 0) value_store(value_default(s.type), out->data());
            b = out;
        }
        if (!columns_.push(AttrColumn{s.name_id, s.type, b})) {
            buffer_release(host_, b);
            return false;
        }
    }
    return true;
}

bool AttrTable::append(const AttrTable& src, uint32_t first, uint32_t n, const Frame& frame)
{
    const uint32_t base = rows_;
    if (base == 0 && columns_.empty() && first == 0 && n == src.rows_) return share_from(src);
    // Columns new to this table take their default for the rows already here.
    for (uint32_t c = 0; c < src.columns_.size(); ++c) {
        const AttrColumn& s = src.columns_[c];
        if (find(s.name_id) >= 0) continue;
        const Value fill = base == 0 ? src.get(int32_t(c), first) : value_default(s.type);
        if (create(s.name_id, s.type, fill) < 0) return false;
    }
    if (!set_rows(base + n)) return false;
    for (uint32_t c = 0; c < columns_.size(); ++c) {
        const int32_t from = src.find(columns_[c].name_id);
        for (uint32_t i = 0; i < n; ++i) {
            const Value v = from >= 0 ? src.get(from, first + i) : value_default(columns_[c].type);
            Value converted;
            if (!value_convert(v, columns_[c].type, frame, &converted)) converted = value_default(columns_[c].type);
            if (!set(int32_t(c), base + i, converted, frame)) return false;
        }
    }
    return true;
}

bool AttrTable::merge_columns(const AttrTable& src, const uint32_t* source_rows, bool overwrite)
{
    for (uint32_t c = 0; c < src.columns_.size(); ++c) {
        const AttrColumn& s = src.columns_[c];
        const int32_t existing = find(s.name_id);
        if (existing >= 0 && !overwrite) continue;
        AttrBuffer* b = s.buffer;
        if (b->count == 1) {
            buffer_retain(b);
        } else {
            AttrBuffer* out = buffer_new(host_, rows_ ? rows_ : 1, rows_, b->stride);
            if (!out) return false;
            for (uint32_t i = 0; i < (rows_ ? rows_ : 1); ++i) {
                const uint32_t from = source_rows ? source_rows[i] : i;
                memcpy(out->data() + size_t(i) * b->stride, b->data() + size_t(from < b->count ? from : 0) * b->stride,
                       b->stride);
            }
            b = out;
        }
        if (existing >= 0) {
            buffer_release(host_, columns_[existing].buffer);
            columns_[existing].type = s.type;
            columns_[existing].buffer = b;
        } else if (!columns_.push(AttrColumn{s.name_id, s.type, b})) {
            buffer_release(host_, b);
            return false;
        }
    }
    return true;
}

uint64_t AttrTable::bytes() const
{
    uint64_t total = uint64_t(columns_.capacity()) * sizeof(AttrColumn);
    for (uint32_t i = 0; i < columns_.size(); ++i)
        total += sizeof(AttrBuffer) + uint64_t(columns_[i].buffer->capacity) * columns_[i].buffer->stride;
    return total;
}

uint32_t AttrTable::crc(uint32_t seed) const
{
    uint32_t crc = ages::crc32(&rows_, sizeof rows_, seed);
    for (uint32_t i = 0; i < columns_.size(); ++i) {
        const AttrColumn& c = columns_[i];
        crc = ages::crc32(&c.name_id, sizeof c.name_id, crc);
        crc = ages::crc32(&c.type, sizeof c.type, crc);
        // A single value and a full column of that value hash the same.
        const uint32_t n = rows_ ? rows_ : 1;
        const bool single = c.buffer->count == 1;
        for (uint32_t r = 0; r < n; ++r)
            crc = ages::crc32(c.buffer->data() + (single ? 0 : size_t(r) * c.buffer->stride), c.buffer->stride, crc);
    }
    return crc;
}

}  // namespace pcg
}  // namespace ages
