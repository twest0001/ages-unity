// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/Metadata/PCGMetadataMathsOpElement.cpp,
//   PCGMetadataMaths.inl, PCGMetadataOpElementBase.cpp, Public/Metadata/PCGMetadataAttributeTraits.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Attribute maths: up to three operands, element by element, written onto a copy
// of one of them.
#include "math/trig.hpp"
#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

constexpr uint32_t kMaxOperands = 3;
constexpr double kZeroTolerance = 1e-8;

uint32_t operand_count(uint32_t op) { return op < AGES_PCG_MATH_ADD ? 1 : (op < AGES_PCG_MATH_CLAMP ? 2 : 3); }
bool known_op(uint32_t op)
{
    return (op >= AGES_PCG_MATH_SIGN && op <= AGES_PCG_MATH_NEGATE) ||
           (op >= AGES_PCG_MATH_ADD && op <= AGES_PCG_MATH_SET) ||
           (op >= AGES_PCG_MATH_CLAMP && op <= AGES_PCG_MATH_ADD_MODULO);
}
bool is_rounding(uint32_t op)
{
    return op == AGES_PCG_MATH_ROUND || op == AGES_PCG_MATH_TRUNCATE || op == AGES_PCG_MATH_FLOOR ||
           op == AGES_PCG_MATH_CEIL;
}
bool is_fractional(uint32_t op)
{
    return op == AGES_PCG_MATH_DIVIDE || op == AGES_PCG_MATH_SQRT || op == AGES_PCG_MATH_POW || op == AGES_PCG_MATH_LERP;
}

bool is_integer(int32_t t) { return t == AGES_PCG_ATTR_BOOL || t == AGES_PCG_ATTR_I32 || t == AGES_PCG_ATTR_I64; }
bool is_real(int32_t t) { return t == AGES_PCG_ATTR_F32 || t == AGES_PCG_ATTR_F64; }
bool is_plain_vector(int32_t t)
{
    return t == AGES_PCG_ATTR_VEC2 || t == AGES_PCG_ATTR_VEC3 || t == AGES_PCG_ATTR_VEC4;
}
bool is_arithmetic(int32_t t) { return is_integer(t) || is_real(t) || is_plain_vector(t); }
bool broadcasts(int32_t from, int32_t to)
{
    return attr_can_broaden(from, to) || (attr_type_numeric(from) && from != AGES_PCG_ATTR_BOOL && is_plain_vector(to));
}

/* ---- integers --------------------------------------------------------------- */
int64_t wrap_add(int64_t a, int64_t b) { return int64_t(uint64_t(a) + uint64_t(b)); }
int64_t wrap_sub(int64_t a, int64_t b) { return int64_t(uint64_t(a) - uint64_t(b)); }
int64_t wrap_mul(int64_t a, int64_t b) { return int64_t(uint64_t(a) * uint64_t(b)); }
int64_t remainder_of(int64_t a, int64_t b) { return b != 0 && b != -1 ? a % b : 0; }

double signed_pow(double x, double y)
{
    if (x >= 0) return trig::pow(x, y);
    if (dfloor(y) != y) return __builtin_nan("");
    const bool odd = dfloor(y * 0.5) * 2.0 != y;
    return odd ? -trig::pow(-x, y) : trig::pow(-x, y);
}

int64_t integer_op(uint32_t op, int64_t a, int64_t b, int64_t c)
{
    switch (op) {
    case AGES_PCG_MATH_SIGN: return a > 0 ? 1 : (a < 0 ? -1 : 0);
    case AGES_PCG_MATH_FRAC: return 0;
    case AGES_PCG_MATH_SQRT: return to_i64(dsqrt(double(a)));
    case AGES_PCG_MATH_ABS: return a < 0 ? wrap_sub(0, a) : a;
    case AGES_PCG_MATH_ONE_MINUS: return wrap_sub(1, a);
    case AGES_PCG_MATH_INC: return wrap_add(a, 1);
    case AGES_PCG_MATH_DEC: return wrap_sub(a, 1);
    case AGES_PCG_MATH_NEGATE: return wrap_sub(0, a);
    case AGES_PCG_MATH_ADD: return wrap_add(a, b);
    case AGES_PCG_MATH_SUBTRACT: return wrap_sub(a, b);
    case AGES_PCG_MATH_MULTIPLY: return wrap_mul(a, b);
    case AGES_PCG_MATH_DIVIDE: return b == 0 ? 0 : (b == -1 ? wrap_sub(0, a) : a / b);
    case AGES_PCG_MATH_MAX:
    case AGES_PCG_MATH_CLAMP_MIN: return a >= b ? a : b;
    case AGES_PCG_MATH_MIN:
    case AGES_PCG_MATH_CLAMP_MAX: return a <= b ? a : b;
    case AGES_PCG_MATH_POW: return to_i64(signed_pow(double(a), double(b)));
    case AGES_PCG_MATH_MODULO: return remainder_of(a, b);
    case AGES_PCG_MATH_SET: return b;
    case AGES_PCG_MATH_CLAMP: return a < b ? b : (a < c ? a : c);
    case AGES_PCG_MATH_LERP: return wrap_add(a, wrap_mul(c, wrap_sub(b, a)));
    case AGES_PCG_MATH_MUL_ADD: return wrap_add(a, wrap_mul(b, c));
    case AGES_PCG_MATH_ADD_MODULO: {
        const int64_t r = remainder_of(wrap_add(a, b), c);
        return r >= 0 ? r : wrap_add(r, c);
    }
    default: return a;  // rounding an integer changes nothing
    }
}

/* ---- reals ------------------------------------------------------------------ */
// The original rounds half up, and takes remainders of rounded values.
double round_half_up(double v) { return dfloor(v + 0.5); }
double real_remainder(double a, double b) { return double(remainder_of(to_i64(round_half_up(a)), to_i64(round_half_up(b)))); }

// One component. Division by zero is decided by the caller.
double real_op(uint32_t op, double a, double b, double c)
{
    switch (op) {
    case AGES_PCG_MATH_SIGN: return a > 0 ? 1.0 : (a < 0 ? -1.0 : 0.0);
    case AGES_PCG_MATH_FRAC: return dfrac(a);
    case AGES_PCG_MATH_TRUNCATE: return dtrunc(a);
    case AGES_PCG_MATH_ROUND: return round_half_up(a);
    case AGES_PCG_MATH_SQRT: return dsqrt(a);
    case AGES_PCG_MATH_ABS: return dabs(a);
    case AGES_PCG_MATH_FLOOR: return dfloor(a);
    case AGES_PCG_MATH_CEIL: return dceil(a);
    case AGES_PCG_MATH_ONE_MINUS: return 1.0 - a;
    case AGES_PCG_MATH_INC: return a + 1.0;
    case AGES_PCG_MATH_DEC: return a - 1.0;
    case AGES_PCG_MATH_NEGATE: return -a;
    case AGES_PCG_MATH_ADD: return a + b;
    case AGES_PCG_MATH_SUBTRACT: return a - b;
    case AGES_PCG_MATH_MULTIPLY: return a * b;
    case AGES_PCG_MATH_DIVIDE: return a / b;
    case AGES_PCG_MATH_MAX:
    case AGES_PCG_MATH_CLAMP_MIN: return a >= b ? a : b;
    case AGES_PCG_MATH_MIN:
    case AGES_PCG_MATH_CLAMP_MAX: return a <= b ? a : b;
    case AGES_PCG_MATH_POW: return signed_pow(a, b);
    case AGES_PCG_MATH_MODULO: return real_remainder(a, b);
    case AGES_PCG_MATH_SET: return b;
    case AGES_PCG_MATH_CLAMP: return a < b ? b : (a < c ? a : c);
    case AGES_PCG_MATH_LERP: return a + c * (b - a);
    case AGES_PCG_MATH_MUL_ADD: return a + b * c;
    case AGES_PCG_MATH_ADD_MODULO: {
        const double r = real_remainder(a + b, c);
        return r >= 0 ? r : r + c;
    }
    default: return a;
    }
}

// Operands and result all have the type of v[0].
Value compute(uint32_t op, const Value* v)
{
    const int32_t type = v[0].type;
    if (op == AGES_PCG_MATH_SET) return v[1];
    if (is_integer(type)) {
        const int64_t r = integer_op(op, v[0].i, v[1].i, v[2].i);
        if (type == AGES_PCG_ATTR_BOOL) return value_bool(r != 0);
        return type == AGES_PCG_ATTR_I32 ? value_i32(int32_t(r)) : value_i64(r);
    }
    const uint32_t width = is_real(type) ? 1 : attr_vector_width(type);
    Value out = v[0];
    bool zero_divisor = op == AGES_PCG_MATH_DIVIDE;
    for (uint32_t k = 0; zero_divisor && k < width; ++k) zero_divisor = dabs(v[1].d[k]) <= kZeroTolerance;
    for (uint32_t k = 0; k < width; ++k) {
        // The original takes the first component of the third operand for a vec2.
        const uint32_t third = op == AGES_PCG_MATH_ADD_MODULO && type == AGES_PCG_ATTR_VEC2 ? 0 : k;
        out.d[k] = zero_divisor ? 0.0 : real_op(op, v[0].d[k], v[1].d[k], v[2].d[third]);
    }
    if (type == AGES_PCG_ATTR_F32) out.d[0] = static_cast<float>(out.d[0]);
    return out;
}

/* ---- node ------------------------------------------------------------------- */
constexpr uint32_t kOperandData = AGES_PCG_DATA_SPATIAL | AGES_PCG_DATA_PARAM;
constexpr PinSpec kPins[] = {pin_in("InA", kOperandData, AGES_PCG_PINF_REQUIRED), pin_in("InB", kOperandData),
                             pin_in("InC", kOperandData), pin_out("Out", kOperandData)};
const ages_pcg_metadata_maths_settings kDefaults = {AGES_PCG_MATH_ADD, 0,             0,             AGES_PCG_NONE,
                                                    AGES_PCG_NONE,     AGES_PCG_NONE, AGES_PCG_NONE, 0};

bool validate(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_metadata_maths_settings*>(p);
    if (!known_op(s.operation)) return bad_setting(diag, "operation");
    return check_selector(strings, s.input1_sel, diag, "input1_sel") &&
           check_selector(strings, s.input2_sel, diag, "input2_sel") &&
           check_selector(strings, s.input3_sel, diag, "input3_sel") &&
           check_selector(strings, s.output_sel, diag, "output_sel");
}

Selector special_selector(int32_t base)
{
    Selector s = selector_none();
    s.domain = AGES_PCG_DOMAIN_ELEMENTS;
    s.base = base;
    return s;
}

uint32_t values_of(const AccessTarget& t, const Selector& sel)
{
    return sel.domain == AGES_PCG_DOMAIN_DATA ? 1 : t.element_count();
}

// The pin whose data is copied: the named one, else the first spatial operand.
uint32_t primary_pin(const TaskCtx& ctx, uint32_t operands)
{
    const auto& s = settings<ages_pcg_metadata_maths_settings>(ctx);
    for (uint32_t k = 0; k < operands; ++k)
        if (s.output_data_from_pin == kPins[k].label) return k;
    for (uint32_t k = 0; k < operands; ++k)
        if (item_count(ctx, k) && (data_kind(item(ctx, k, 0)) & AGES_PCG_DATA_SPATIAL)) return k;
    return 0;
}

struct Operands {
    uint32_t count;  // pins used
    uint32_t primary;
    const Data* data[kMaxOperands];
};

bool pass(TaskCtx& ctx, uint32_t pin, uint32_t i)
{
    return i >= item_count(ctx, pin) || ctx.out->publish(0, ctx.inputs[pin].items[i]);
}

Step apply_one(TaskCtx& ctx, const Operands& in, uint32_t iteration)
{
    const auto& s = settings<ages_pcg_metadata_maths_settings>(ctx);
    const uint32_t op = s.operation;
    const Data* primary = in.data[in.primary];
    const Frame frame = frame_of(ctx);
    const uint32_t selectors[kMaxOperands] = {s.input1_sel, s.input2_sel, s.input3_sel};

    AccessTarget target[kMaxOperands] = {};
    Selector sel[kMaxOperands] = {};
    uint32_t values[kMaxOperands] = {};
    int32_t common = 0;
    for (uint32_t k = 0; k < in.count; ++k) {
        const Data* d = in.data[k];
        if (is_points(d) && !as_points(d)->points.size())
            return pass(ctx, in.primary, iteration) ? Step::Done : out_of_memory(ctx);
        if (data_kind(d) != data_kind(primary) && data_kind(d) != AGES_PCG_DATA_PARAM)
            return fail(ctx, "attribute maths: operands must be attribute sets or the same kind of data");
        Selector wanted;
        if (!read_selector(*ctx.strings, selectors[k], special_selector(SEL_LAST), &wanted))
            return fail(ctx, "attribute maths: bad input selector");
        target[k] = access(as_pcg(d));
        sel[k] = selector_resolve(wanted, as_pcg(d)->last, nullptr);
        const int32_t type = selector_type(target[k], sel[k]);
        if (!type) return fail(ctx, "attribute maths: an input attribute does not exist");
        if (op != AGES_PCG_MATH_SET && !is_arithmetic(type))
            return fail(ctx, "attribute maths: an input has a type the operation does not take");
        if (!common || (type != common && broadcasts(common, type))) common = type;
        else if (type != common && !broadcasts(type, common))
            return fail(ctx, "attribute maths: the input types do not combine");
        values[k] = values_of(target[k], sel[k]);
    }

    const uint32_t elements = values[in.primary];
    for (uint32_t k = 0; k < in.count; ++k) {
        if (!values[k]) return pass(ctx, in.primary, iteration) ? Step::Done : out_of_memory(ctx);
        if (elements % values[k] != 0) return fail(ctx, "attribute maths: element counts do not match");
    }

    int32_t out_type = common, work = common;
    if (s.force_rounding_to_int && is_real(common) && is_rounding(op)) out_type = AGES_PCG_ATTR_I64;
    if (s.force_to_double && is_integer(common) && common != AGES_PCG_ATTR_BOOL && is_fractional(op))
        out_type = work = AGES_PCG_ATTR_F64;

    Selector wanted;
    if (!read_selector(*ctx.strings, s.output_sel, special_selector(SEL_SOURCE), &wanted))
        return fail(ctx, "attribute maths: bad output selector");
    const Selector out_sel = selector_resolve(wanted, as_pcg(primary)->last, &sel[in.primary]);
    if (out_sel.domain == AGES_PCG_DOMAIN_DATA && elements > 1)
        return fail(ctx, "attribute maths: many values cannot go to one data attribute");

    PcgData* out = data_clone(primary);
    if (!out) return out_of_memory(ctx);
    out->tags = primary->tags;
    const bool attribute = out_sel.base == SEL_ATTRIBUTE && !out_sel.extractor_count;
    if (attribute) {
        // A new attribute of the operation's type, replacing any of that name.
        AttrTable& table = out_sel.domain == AGES_PCG_DOMAIN_DATA ? out->domain : out->elements;
        table.remove(out_sel.name_id);
        if (table.create(out_sel.name_id, out_type, value_default(out_type)) < 0) {
            data_free(out);
            return out_of_memory(ctx);
        }
        out->last = out_sel;
    } else {
        const int32_t type = selector_type(access(out), out_sel);
        if (!type || !broadcasts(out_type, type)) {
            data_free(out);
            return fail(ctx, "attribute maths: the output cannot hold the result");
        }
    }

    const AccessTarget written = access(out);
    const uint32_t room = values_of(written, out_sel);
    for (uint32_t i = 0; i < elements && i < room; ++i) {
        Value v[kMaxOperands] = {};
        for (uint32_t k = 0; k < in.count; ++k) {
            Value raw;
            if (!selector_read(target[k], sel[k], i % values[k], &raw) || !value_convert(raw, work, frame, &v[k])) {
                data_free(out);
                return fail(ctx, "attribute maths: an input could not be read");
            }
        }
        Value result = compute(op, v), stored;
        if (!value_convert(result, out_type, frame, &stored) || !selector_write(written, out_sel, i, stored)) {
            data_free(out);
            return out_of_memory(ctx);
        }
    }
    return publish(ctx, 0, out) ? Step::Done : out_of_memory(ctx);
}

Step run(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_metadata_maths_settings>(ctx);
    Operands in = {};
    in.count = operand_count(s.operation);
    in.primary = primary_pin(ctx, in.count);

    uint32_t iterations = 1;
    bool missing = false;
    for (uint32_t k = 0; k < in.count; ++k) {
        const uint32_t n = item_count(ctx, k);
        missing = missing || !n;
        if (n > 1 && iterations > 1 && n != iterations)
            return fail(ctx, "attribute maths: pins must carry one item or the same number of items");
        if (n > iterations) iterations = n;
    }
    // Without every operand the primary data passes through.
    if (missing) {
        for (uint32_t i = 0; i < iterations; ++i)
            if (!pass(ctx, in.primary, i)) return out_of_memory(ctx);
        return Step::Done;
    }
    for (uint32_t i = 0; i < iterations; ++i) {
        for (uint32_t k = 0; k < in.count; ++k) in.data[k] = item(ctx, k, item_count(ctx, k) == 1 ? 0 : i);
        if (apply_one(ctx, in, i) == Step::Error) return Step::Error;
    }
    return Step::Done;
}

}  // namespace

void add_maths_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_METADATA_MATHS, "MetadataMaths", 0, kPins);
    k.settings_size = sizeof kDefaults;
    k.default_settings = &kDefaults;
    k.validate = &validate;
    k.run_slice = &run;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
