// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGAttributeFilter.cpp, PCGCreateAttribute.cpp,
//   Public/Elements/PCGAttributeFilter.h, Public/Metadata/PCGMetadataAttributeTraits.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Filtering by an attribute's value, and adding a constant attribute.
#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

constexpr uint32_t kAnyData = 0xFFFFFFFFu;
constexpr double kEqualTolerance = 1e-8;

bool is_text(int32_t t) { return t == AGES_PCG_ATTR_NAME || t == AGES_PCG_ATTR_STRING; }
bool is_plain_vector(int32_t t)
{
    return t == AGES_PCG_ATTR_VEC2 || t == AGES_PCG_ATTR_VEC3 || t == AGES_PCG_ATTR_VEC4;
}
// Types with an order.
bool can_compare(int32_t t) { return attr_type_numeric(t) || is_plain_vector(t) || t == AGES_PCG_ATTR_STRING; }
// Whether a threshold of type `from` can be read as the target's type.
bool threshold_fits(int32_t from, int32_t to)
{
    if (from == to || attr_can_broaden(from, to)) return true;
    if (attr_type_numeric(from) && from != AGES_PCG_ATTR_BOOL && is_plain_vector(to)) return true;
    return is_text(from) && is_text(to);
}

// "@Last", what a selector that isn't set means.
Selector selector_last()
{
    Selector s = selector_none();
    s.domain = AGES_PCG_DOMAIN_ELEMENTS;
    s.base = SEL_LAST;
    return s;
}

const char* text_of(const Strings& strings, const Value& v)
{
    const char* s = strings.text(static_cast<uint32_t>(v.u));
    return s ? s : "";
}

bool equal_values(const Strings& strings, const Value& a, const Value& b)
{
    if (is_text(a.type))
        return a.u == b.u || (strings.text(uint32_t(a.u)) && strings.text(uint32_t(b.u)) &&
                              compare_no_case(text_of(strings, a), text_of(strings, b)) == 0);
    if (attr_type_numeric(a.type) && a.type != AGES_PCG_ATTR_F32 && a.type != AGES_PCG_ATTR_F64) return a.i == b.i;
    if (a.type == AGES_PCG_ATTR_ASSET) return a.u == b.u;
    const uint32_t n = a.type == AGES_PCG_ATTR_F32 ? 1 : attr_type_size(a.type) / 8;
    for (uint32_t i = 0; i < n; ++i)
        if (!(dabs(a.d[i] - b.d[i]) <= kEqualTolerance)) return false;
    return true;
}

template <class T>
bool ordered(uint32_t op, T a, T b)
{
    switch (op) {
    case AGES_PCG_FILTEROP_GREATER: return a > b;
    case AGES_PCG_FILTEROP_GREATER_OR_EQUAL: return a >= b;
    case AGES_PCG_FILTEROP_LESSER: return a < b;
    default: return a <= b;
    }
}

// `b` has the type of `a`.
bool apply_compare(const Strings& strings, uint32_t op, const Value& a, const Value& b)
{
    switch (op) {
    case AGES_PCG_FILTEROP_EQUAL: return equal_values(strings, a, b);
    case AGES_PCG_FILTEROP_NOT_EQUAL: return !equal_values(strings, a, b);
    case AGES_PCG_FILTEROP_SUBSTRING:
        return is_text(a.type) && contains_no_case(text_of(strings, a), text_of(strings, b));
    case AGES_PCG_FILTEROP_MATCHES:
        return is_text(a.type) && matches_wildcard(text_of(strings, a), text_of(strings, b));
    default: break;
    }
    if (a.type == AGES_PCG_ATTR_STRING) return ordered(op, compare_no_case(text_of(strings, a), text_of(strings, b)), 0);
    if (a.type == AGES_PCG_ATTR_F32 || a.type == AGES_PCG_ATTR_F64) return ordered(op, a.d[0], b.d[0]);
    if (attr_type_numeric(a.type)) return ordered(op, a.i, b.i);
    if (!is_plain_vector(a.type)) return false;
    // Vectors are ordered when every component is.
    for (uint32_t i = 0; i < attr_vector_width(a.type); ++i)
        if (!ordered(op, a.d[i], b.d[i])) return false;
    return true;
}

// Where one threshold's value for element i comes from.
struct Threshold {
    bool constant = false;
    Value value{};
    AccessTarget target{};
    Selector selector{};
    uint32_t count = 1;
    PointData* sampled = nullptr;  // owned: the filter data at the input's points
    ages::Array<uint8_t> missed;

    ~Threshold()
    {
        if (sampled) data_free(sampled);
    }
    bool skipped(uint32_t i) const { return !missed.empty() && missed[i]; }
    bool read(uint32_t i, Value* out) const
    {
        if (constant) {
            *out = value;
            return true;
        }
        return selector_read(target, selector, i % count, out);
    }
    int32_t type() const { return constant ? value.type : selector_type(target, selector); }
};

uint32_t values_of(const AccessTarget& t, const Selector& sel)
{
    return sel.domain == AGES_PCG_DOMAIN_DATA ? 1 : t.element_count();
}

// False when the threshold can't be had; the input then passes the filter.
// *failed is set on running out of memory.
bool prepare_threshold(TaskCtx& ctx, const ages_pcg_filter_threshold& s, uint32_t filter_pin, const PcgData* input,
                       uint32_t elements, Threshold* t, bool* failed)
{
    if (s.use_constant) {
        t->constant = true;
        return read_constant(*ctx.strings, s.constant, &t->value);
    }
    Selector wanted;
    if (!read_selector(*ctx.strings, s.attribute_sel, selector_last(), &wanted)) return false;

    const Data* data = item_count(ctx, filter_pin) ? item(ctx, filter_pin, 0) : static_cast<const Data*>(input);
    const bool own = data == static_cast<const Data*>(input);
    const bool spatial = (data_kind(data) & AGES_PCG_DATA_SPATIAL) != 0;
    const bool by_position = !own && spatial && is_points(input) && (!is_points(data) || s.use_spatial_query != 0);
    if (!by_position) {
        if (!own && spatial && !is_points(data)) return false;  // nothing to sample it at
        const PcgData* from = as_pcg(data);
        t->target = access(from);
        t->selector = selector_resolve(wanted, from->last, nullptr);
        t->count = values_of(t->target, t->selector);
        if (!t->count) return false;
        return !(is_points(data) && !own) || t->count == elements || t->count == 1;
    }

    if (!spatial_samplable(data)) return false;
    const PcgData* from = as_pcg(data);
    const PointData* points = as_points(static_cast<const Data*>(input));
    PointData* out = point_data_new(*ctx.host, frame_of(ctx));
    if (!out || !data_inherit(out, from)) {
        if (out) data_free(out);
        *failed = true;
        return false;
    }
    t->sampled = out;
    for (uint32_t c = 0; c < from->elements.column_count(); ++c) {
        const AttrColumn& column = from->elements.column(c);
        if (out->elements.create(column.name_id, column.type, value_default(column.type)) < 0) *failed = true;
    }
    t->missed.init(*ctx.host, AGES_MEM_TEMP);
    if (*failed || !t->missed.resize(elements)) {
        *failed = true;
        return false;
    }
    AttrRow attrs;
    attrs.init(*ctx.host);
    for (uint32_t i = 0; i < elements; ++i) {
        const Point at = point_to_c(points->frame, points->points.get(i));
        Point sample;
        attrs.clear();
        if (!spatial_sample(data, at.transform, box(at.bounds_min, at.bounds_max), &sample, &attrs)) {
            t->missed[i] = 1;
            sample = default_point();
            attrs.clear();
        }
        if (!push_point(out, sample, &attrs)) {
            *failed = true;
            return false;
        }
    }
    t->target = access(out);
    t->selector = selector_resolve(wanted, from->last, nullptr);
    t->count = values_of(t->target, t->selector);
    return t->count != 0;
}

/* ---- ATTRIBUTE_FILTER, ATTRIBUTE_FILTER_RANGE -------------------------------- */
enum : uint32_t { FILTER_IN, FILTER_FILTER };
enum : uint32_t { FILTER_INSIDE, FILTER_OUTSIDE };
constexpr uint32_t kFilterable = AGES_PCG_DATA_SPATIAL | AGES_PCG_DATA_PARAM;
constexpr PinSpec kFilterPins[] = {pin_in("In", kFilterable, AGES_PCG_PINF_REQUIRED), pin_in("Filter", kAnyData),
                                   pin_out("Inside Filter", AGES_PCG_DATA_POINT | AGES_PCG_DATA_PARAM),
                                   pin_out("Outside Filter", AGES_PCG_DATA_POINT | AGES_PCG_DATA_PARAM)};
// A newly placed node of the original reads thresholds by index, not by position.
constexpr ages_pcg_filter_threshold kThreshold = {{0, 0, 0}, 0, AGES_PCG_NONE, 0, 1};
const ages_pcg_attribute_filter_settings kFilterDefaults = {AGES_PCG_FILTEROP_GREATER, AGES_PCG_NONE, kThreshold, 1, 0};
const ages_pcg_attribute_filter_range_settings kRangeDefaults = {AGES_PCG_NONE, 1, kThreshold, kThreshold};

struct FilterJob {
    uint32_t op;  // ignored for a range
    uint32_t target_sel;
    const ages_pcg_filter_threshold* low;
    const ages_pcg_filter_threshold* high;  // null unless a range
    uint32_t even_if_empty;
};

bool publish_rows(TaskCtx& ctx, uint32_t pin, const Data* source, const ages::Array<uint32_t>& rows)
{
    if (is_points(source)) {
        PointData* out = point_data_gather(as_points(source), rows.data(), rows.size());
        return out && publish(ctx, pin, out);
    }
    const PcgData* from = as_pcg(source);
    ParamData* out = param_data_new(*ctx.host, from->frame);
    if (!out) return false;
    if (!data_inherit(out, from) || !out->elements.gather_from(from->elements, rows.data(), rows.size())) {
        data_free(out);
        return false;
    }
    return publish(ctx, pin, out);
}

Step filter_one(TaskCtx& ctx, const FilterJob& job, Data* source)
{
    const bool points = is_points(source);
    if (!points && data_kind(source) != AGES_PCG_DATA_PARAM) {
        warn(ctx, "filter input is neither points nor an attribute set; convert it to points first");
        return Step::Done;
    }
    auto forward = [&](uint32_t pin) { return ctx.out->publish(pin, source) ? Step::Done : out_of_memory(ctx); };

    const PcgData* input = as_pcg(source);
    Selector wanted;
    if (!read_selector(*ctx.strings, job.target_sel, selector_last(), &wanted)) return forward(FILTER_OUTSIDE);
    const AccessTarget target = access(input);
    const Selector sel = selector_resolve(wanted, input->last, nullptr);
    const int32_t type = selector_type(target, sel);
    if (!type) {
        warn(ctx, "the data lacks the attribute to filter on");
        return forward(FILTER_OUTSIDE);
    }
    const uint32_t elements = points ? as_points(source)->points.size() : input->elements.rows();
    const uint32_t target_count = values_of(target, sel);
    if (!elements || !target_count) return forward(FILTER_INSIDE);

    const bool range = job.high != nullptr;
    const bool strings = !range && (job.op == AGES_PCG_FILTEROP_SUBSTRING || job.op == AGES_PCG_FILTEROP_MATCHES);
    const bool order = range || (!strings && job.op != AGES_PCG_FILTEROP_EQUAL && job.op != AGES_PCG_FILTEROP_NOT_EQUAL);
    Threshold thresholds[2];
    const uint32_t n = range ? 2 : 1;
    for (uint32_t k = 0; k < n; ++k) {
        bool failed = false;
        Threshold& t = thresholds[k];
        const bool ready = prepare_threshold(ctx, k ? *job.high : *job.low, FILTER_FILTER, input, elements, &t, &failed);
        if (failed) return out_of_memory(ctx);
        const int32_t from = ready ? t.type() : 0;
        if (!from || !threshold_fits(from, type) || (order && !can_compare(from)) || (strings && !is_text(from))) {
            warn(ctx, "the filter threshold is missing or does not compare with the attribute");
            return forward(FILTER_INSIDE);
        }
    }

    ages::Array<uint32_t> inside, outside;
    inside.init(*ctx.host, AGES_MEM_TEMP);
    outside.init(*ctx.host, AGES_MEM_TEMP);
    const Frame frame = frame_of(ctx);
    for (uint32_t i = 0; i < elements; ++i) {
        Value value;
        if (!selector_read(target, sel, i % target_count, &value)) return forward(FILTER_INSIDE);
        bool keep = true;
        if (!thresholds[0].skipped(i) && !(range && thresholds[1].skipped(i))) {
            for (uint32_t k = 0; keep && k < n; ++k) {
                Value raw, limit;
                if (!thresholds[k].read(i, &raw) || !value_convert(raw, value.type, frame, &limit))
                    return forward(FILTER_INSIDE);
                uint32_t op = job.op;
                if (range) {
                    const bool inclusive = (k ? job.high : job.low)->inclusive != 0;
                    if (k)
                        op = inclusive ? AGES_PCG_FILTEROP_LESSER_OR_EQUAL : AGES_PCG_FILTEROP_LESSER;
                    else
                        op = inclusive ? AGES_PCG_FILTEROP_GREATER_OR_EQUAL : AGES_PCG_FILTEROP_GREATER;
                }
                keep = apply_compare(*ctx.strings, op, value, limit);
            }
        }
        if (!(keep ? inside : outside).push(i)) return out_of_memory(ctx);
    }
    if ((inside.size() || job.even_if_empty) && !publish_rows(ctx, FILTER_INSIDE, source, inside))
        return out_of_memory(ctx);
    if ((outside.size() || job.even_if_empty) && !publish_rows(ctx, FILTER_OUTSIDE, source, outside))
        return out_of_memory(ctx);
    return Step::Done;
}

Step filter_all(TaskCtx& ctx, const FilterJob& job)
{
    for (uint32_t i = 0; i < item_count(ctx, FILTER_IN); ++i)
        if (filter_one(ctx, job, ctx.inputs[FILTER_IN].items[i]) == Step::Error) return Step::Error;
    return Step::Done;
}

Step run_filter(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_attribute_filter_settings>(ctx);
    return filter_all(ctx, FilterJob{s.op, s.target_sel, &s.threshold, nullptr, s.generate_output_even_if_empty});
}

Step run_range(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_attribute_filter_range_settings>(ctx);
    return filter_all(ctx, FilterJob{0, s.target_sel, &s.min_threshold, &s.max_threshold,
                                     s.generate_output_even_if_empty});
}

bool check_threshold(const ages_pcg_filter_threshold& t, const Strings& strings, DiagSink& diag, const char* field)
{
    if (t.use_constant) return check_constant(strings, t.constant, diag, field);
    return check_selector(strings, t.attribute_sel, diag, field);
}

bool validate_filter(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_attribute_filter_settings*>(p);
    return check_enum(diag, s.op, AGES_PCG_FILTEROP_MATCHES, "op") &&
           check_selector(strings, s.target_sel, diag, "target_sel") &&
           check_threshold(s.threshold, strings, diag, "threshold");
}

bool validate_range(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_attribute_filter_range_settings*>(p);
    return check_selector(strings, s.target_sel, diag, "target_sel") &&
           check_threshold(s.min_threshold, strings, diag, "min_threshold") &&
           check_threshold(s.max_threshold, strings, diag, "max_threshold");
}

/* ---- CREATE_ATTRIBUTE -------------------------------------------------------- */
constexpr PinSpec kCreatePins[] = {pin_in("In", kAnyData), pin_out("Out", kAnyData)};
const ages_pcg_create_attribute_settings kCreateDefaults = {{0, 0, 0}, 0, AGES_PCG_DOMAIN_ELEMENTS};

bool validate_create(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_create_attribute_settings*>(p);
    return check_enum(diag, uint32_t(s.domain), AGES_PCG_DOMAIN_DATA, "domain") &&
           check_constant(strings, s.value, diag, "value");
}

// The rows the attribute is set on.
uint32_t element_rows(const PcgData* d)
{
    switch (data_kind(d)) {
    case AGES_PCG_DATA_POINT: return static_cast<const PointData*>(d)->points.size();
    case AGES_PCG_DATA_SPLINE: return static_cast<const SplineData*>(d)->control.size();
    case AGES_PCG_DATA_MESH: return static_cast<const MeshData*>(d)->positions.size();
    case AGES_PCG_DATA_PARAM: return d->elements.rows() ? d->elements.rows() : 1;
    default: return d->elements.rows();
    }
}

bool add_attribute(PcgData* out, const ages_pcg_create_attribute_settings& s, const Value& value)
{
    const bool data = s.domain == AGES_PCG_DOMAIN_DATA;
    AttrTable& table = data ? out->domain : out->elements;
    if (!data && !table.set_rows(element_rows(out))) return false;
    if (table.create(s.output_name, value.type, value) < 0) return false;
    out->last = selector_attribute(s.output_name, s.domain);
    return true;
}

Step run_create(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_create_attribute_settings>(ctx);
    if (!s.output_name) return fail(ctx, "create attribute: no attribute name is set");
    Value value;
    if (!read_constant(*ctx.strings, s.value, &value)) return fail(ctx, "create attribute: the value can't be read");
    if (!item_count(ctx, 0)) {
        ParamData* out = param_data_new(*ctx.host, frame_of(ctx));
        if (!out) return out_of_memory(ctx);
        // An attribute set has one entry, whichever domain is written.
        if (!out->elements.set_rows(s.domain == AGES_PCG_DOMAIN_DATA ? 0 : 1) || !add_attribute(out, s, value)) {
            data_free(out);
            return out_of_memory(ctx);
        }
        return publish(ctx, 0, out) ? Step::Done : out_of_memory(ctx);
    }
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i) {
        PcgData* out = data_clone(item(ctx, 0, i));
        if (!out) return out_of_memory(ctx);
        out->tags = item(ctx, 0, i)->tags;
        if (!add_attribute(out, s, value)) {
            data_free(out);
            return out_of_memory(ctx);
        }
        if (!publish(ctx, 0, out)) return out_of_memory(ctx);
    }
    return Step::Done;
}

}  // namespace

void add_attribute_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_ATTRIBUTE_FILTER, "AttributeFilter", 0, kFilterPins);
    k.settings_size = sizeof kFilterDefaults;
    k.default_settings = &kFilterDefaults;
    k.validate = &validate_filter;
    k.run_slice = &run_filter;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE, "AttributeFilterRange", 0, kFilterPins);
    k.settings_size = sizeof kRangeDefaults;
    k.default_settings = &kRangeDefaults;
    k.validate = &validate_range;
    k.run_slice = &run_range;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_CREATE_ATTRIBUTE, "CreateAttribute", 0, kCreatePins);
    k.settings_size = sizeof kCreateDefaults;
    k.default_settings = &kCreateDefaults;
    k.validate = &validate_create;
    k.run_slice = &run_create;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
