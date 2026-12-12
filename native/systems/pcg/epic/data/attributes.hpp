// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Metadata/PCGMetadata.h, PCGMetadataCommon.h,
//   Public/Metadata/Accessors/* (semantics: type broadening, defaults, domains)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Attributes as typed columns (DESIGN section 4.3). A column is one shared value or
// one per row; buffers are shared between tables and copied on write. Values are
// stored in the ABI output layout of ages_pcg.h, vectors in host axes.
#ifndef AGES_PCG_EPIC_ATTRIBUTES_HPP
#define AGES_PCG_EPIC_ATTRIBUTES_HPP

#include "ages/core/array.hpp"
#include "epic/data/math.hpp"

namespace ages {
namespace pcg {

// One attribute value of any type.
struct Value {
    int32_t type;
    union {
        double d[10];  // F32, F64 in d[0]; vectors, quat (xyzw), euler, transform (rot4, pos3, scale3)
        int64_t i;     // I32, I64, BOOL
        uint64_t u;    // NAME, STRING (ids), ASSET
    };
};

Value value_default(int32_t type);
Value value_f64(double v);
Value value_f32(float v);
Value value_i32(int32_t v);
Value value_i64(int64_t v);
Value value_bool(bool v);
Value value_name(uint32_t v);
Value value_asset(uint64_t v);
Value value_vec(int32_t type, Vec4 v);  // VEC2, VEC3, VEC4, EULER, QUAT
Value value_vec3(Vec3 v);
Value value_quat(Quat q);
Value value_transform(const Xform& t);

bool attr_type_valid(int32_t type);
bool attr_type_numeric(int32_t type);  // F32 .. I64, BOOL
bool attr_type_vector(int32_t type);   // VEC2 .. VEC4, EULER
uint32_t attr_type_size(int32_t type);
uint32_t attr_vector_width(int32_t type);  // 2, 3, 4 or 0

// Lossless-direction conversion of the original: bool -> i32 -> i64 -> f32 -> f64,
// vec2 -> vec3 -> vec4, euler <-> quat.
bool attr_can_broaden(int32_t from, int32_t to);
// The type two operands combine into, or 0 if they don't.
int32_t attr_common_type(int32_t a, int32_t b);
// Converts (broadening, plus casts and splats used when writing). False if impossible.
bool value_convert(const Value& in, int32_t to, const Frame& frame, Value* out);
// Numeric view of a value's first component.
double value_number(const Value& v);
void value_store(const Value& v, void* out);  // attr_type_size(v.type) bytes
Value value_load(int32_t type, const void* in);
// Total order over values of one type (for matching and filtering).
int value_compare(const Value& a, const Value& b);
bool value_equal(const Value& a, const Value& b);

struct AttrBuffer;

struct AttrColumn {
    uint32_t name_id;
    int32_t type;
    AttrBuffer* buffer;  // count 1 = one value for every row
};

class AttrTable {
public:
    void init(ages::Host host);
    ~AttrTable() { clear(); }
    AttrTable() = default;
    AttrTable(const AttrTable&) = delete;
    AttrTable& operator=(const AttrTable&) = delete;

    void clear();
    uint32_t rows() const { return rows_; }
    bool set_rows(uint32_t rows);

    uint32_t column_count() const { return columns_.size(); }
    const AttrColumn& column(uint32_t i) const { return columns_[i]; }
    int32_t find(uint32_t name_id) const;  // -1 if absent
    // Adds the column (every row = `fill`), or resets an existing one. -1 on failure.
    int32_t create(uint32_t name_id, int32_t type, const Value& fill);
    // The existing column of that name, retyped to `type` if it differs.
    int32_t ensure(uint32_t name_id, int32_t type, const Frame& frame);
    void remove(uint32_t name_id);
    bool is_single(int32_t col) const;

    Value get(int32_t col, uint32_t row) const;
    // `value` is converted to the column type.
    bool set(int32_t col, uint32_t row, const Value& value, const Frame& frame);
    bool set_all(int32_t col, const Value& value, const Frame& frame);

    // Columns share their buffers with `src` until written.
    bool share_from(const AttrTable& src);
    // This table becomes src[indices[0..n)].
    bool gather_from(const AttrTable& src, const uint32_t* indices, uint32_t n);
    // Appends rows [first, first + n) of src; columns are the union.
    bool append(const AttrTable& src, uint32_t first, uint32_t n, const Frame& frame);
    // Copies columns of `src` this table lacks (or all, with overwrite); src row = map(i).
    bool merge_columns(const AttrTable& src, const uint32_t* source_rows, bool overwrite);

    uint64_t bytes() const;
    uint32_t crc(uint32_t seed) const;

private:
    bool make_writable(int32_t col, bool materialize);
    ages::Host host_;
    ages::Array<AttrColumn> columns_;
    uint32_t rows_ = 0;
};

}  // namespace pcg
}  // namespace ages

#endif
