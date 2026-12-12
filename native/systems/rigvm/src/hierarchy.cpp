// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "hierarchy.hpp"

#include <string.h>

#include "ages/animcore/asset_blob.hpp"
#include "ages/animcore/transform.hpp"
#include "ages/core/array.hpp"

namespace ages {
namespace rigvm {

using ages::anim::Transform;
using namespace ages::anim::ops;

namespace {

constexpr uint32_t kMaxName = 255;

ages_transform compose(const ages_transform& parent, const ages_transform& child)
{
    return (Transform::from(child) * Transform::from(parent)).to_ages();
}

ages_transform relative(const ages_transform& model, const ages_transform& parent)
{
    return Transform::from(model).relative_to(Transform::from(parent)).to_ages();
}

bool finite(const ages_transform& t)
{
    const float v[10] = {t.rot.x, t.rot.y, t.rot.z, t.rot.w, t.pos.x,
                         t.pos.y, t.pos.z, t.scale.x, t.scale.y, t.scale.z};
    for (float f : v) {
        if (!__builtin_isfinite(f)) return false;
    }
    return true;
}

bool valid_element(const ages_rigvm_element_record* elements, uint32_t i)
{
    const ages_rigvm_element_record& e = elements[i];
    if (e.kind < AGES_RIGVM_ELEMENT_BONE || e.kind > AGES_RIGVM_ELEMENT_CURVE) return false;
    if (e.parent < -1 || e.parent >= static_cast<int32_t>(i)) return false;
    if (e.parent >= 0) {
        const int32_t parent_kind = elements[e.parent].kind;
        if (parent_kind == AGES_RIGVM_ELEMENT_CURVE || e.kind == AGES_RIGVM_ELEMENT_CURVE) return false;
        // The host pose is a bone tree, so a bone hangs only from a bone.
        if (e.kind == AGES_RIGVM_ELEMENT_BONE && parent_kind != AGES_RIGVM_ELEMENT_BONE) return false;
    }
    const bool control = e.kind == AGES_RIGVM_ELEMENT_CONTROL;
    if (control != (e.control_type != 0)) return false;
    if (control && (e.control_type < AGES_RIGVM_CONTROL_BOOL || e.control_type > AGES_RIGVM_CONTROL_TRANSFORM)) {
        return false;
    }
    return finite(e.initial_local) && finite(e.initial_value);
}

// The transform a control's value applies on top of its offset.
ages_transform value_transform(int32_t control_type, const ages_transform& value)
{
    Transform t;
    switch (control_type) {
    case AGES_RIGVM_CONTROL_POSITION: t.t = value.pos; break;
    case AGES_RIGVM_CONTROL_SCALE: t.s = value.scale; break;
    case AGES_RIGVM_CONTROL_ROTATION: t.q = value.rot; break;
    case AGES_RIGVM_CONTROL_TRANSFORM: return value;
    default: break;  // bool, float, int and vec2 move nothing
    }
    return t.to_ages();
}

// The inverse: the value that makes offset * value equal `local`.
ages_transform local_to_value(int32_t control_type, const ages_transform& local,
                              const ages_transform& offset, const ages_transform& old)
{
    const ages_transform delta = relative(local, offset);
    ages_transform out = old;
    switch (control_type) {
    case AGES_RIGVM_CONTROL_POSITION: out.pos = delta.pos; break;
    case AGES_RIGVM_CONTROL_SCALE: out.scale = delta.scale; break;
    case AGES_RIGVM_CONTROL_ROTATION: out.rot = delta.rot; break;
    case AGES_RIGVM_CONTROL_TRANSFORM: out = delta; break;
    default: break;
    }
    return out;
}

// Per-component limits on position, scale and scalar values. Rotation limits
// need the host-axis Euler split and are not applied yet.
ages_transform apply_limits(const ages_rigvm_element_record& e, ages_transform value)
{
    if (e.limit_mask == 0 || e.control_type == AGES_RIGVM_CONTROL_ROTATION) return value;
    ages_vec3& v = e.control_type == AGES_RIGVM_CONTROL_SCALE ? value.scale : value.pos;
    float* c[3] = {&v.x, &v.y, &v.z};
    for (int a = 0; a < 3; ++a) {
        if ((e.limit_mask & (AGES_RIGVM_LIMIT_MIN_X << a)) && *c[a] < e.limit_min[a]) *c[a] = e.limit_min[a];
        if ((e.limit_mask & (AGES_RIGVM_LIMIT_MAX_X << a)) && *c[a] > e.limit_max[a]) *c[a] = e.limit_max[a];
    }
    return value;
}

uint64_t sort_key(const ages_rigvm_element_record& e)
{
    return (static_cast<uint64_t>(e.kind) << 32) | e.name_id;
}

uint64_t align16(uint64_t n) { return (n + 15u) & ~uint64_t(15u); }

// mark[j] = j is a descendant of `element`. Returns whether any is.
bool mark_descendants(Hierarchy::Data& d, int32_t element)
{
    bool any = false;
    const uint32_t n = d.view.header->element_count;
    for (uint32_t j = static_cast<uint32_t>(element) + 1; j < n; ++j) {
        const int32_t p = d.view.elements[j].parent;
        d.mark[j] = (p == element || (p > element && d.mark[p])) ? 1 : 0;
        any = any || d.mark[j];
    }
    return any;
}

}  // namespace

ages_result hierarchy_cook(Host host, const ages_rigvm_hierarchy_desc* desc, const ages_writer* out)
{
    if (!desc || desc->size < sizeof(*desc) || desc->version != AGES_RIGVM_HIERARCHY_DESC_VERSION ||
        !desc->elements || desc->element_count == 0 || desc->element_count > AGES_RIGVM_MAX_ELEMENTS || !out) {
        return AGES_ERR_INVALID_ARG;
    }
    const uint32_t n = desc->element_count;
    Array<ages_rigvm_element_record> records(host, AGES_MEM_TEMP);
    Array<char> strings(host, AGES_MEM_TEMP);
    if (!records.resize(n)) return AGES_ERR_OUT_OF_MEMORY;

    uint32_t bones = 0, controls = 0, curves = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const ages_rigvm_element_desc& in = desc->elements[i];
        if (!in.name || !in.name[0]) return AGES_ERR_INVALID_ARG;
        uint32_t length = 0;
        while (length <= kMaxName && in.name[length]) ++length;
        if (length > kMaxName) return AGES_ERR_INVALID_ARG;

        ages_rigvm_element_record& r = records[i];
        r.name_id = ages_name_id(in.name);
        r.kind = in.kind;
        r.parent = in.parent;
        r.control_type = in.control_type;
        r.name_offset = strings.size();
        r.limit_mask = in.limit_mask;
        r.initial_local = in.initial_local;
        r.initial_value = in.initial_value;
        memcpy(r.limit_min, in.limit_min, sizeof r.limit_min);
        memcpy(r.limit_max, in.limit_max, sizeof r.limit_max);
        r.initial_local._pad0 = r.initial_local._pad1 = 0.0f;
        r.initial_value._pad0 = r.initial_value._pad1 = 0.0f;
        if (!strings.append(in.name, length + 1)) return AGES_ERR_OUT_OF_MEMORY;
        if (!valid_element(records.data(), i)) return AGES_ERR_INVALID_ARG;
        // Names are unique within a kind (also catches id collisions).
        for (uint32_t k = 0; k < i; ++k) {
            if (sort_key(records[k]) == sort_key(r)) return AGES_ERR_INVALID_ARG;
        }
        bones += r.kind == AGES_RIGVM_ELEMENT_BONE;
        controls += r.kind == AGES_RIGVM_ELEMENT_CONTROL;
        curves += r.kind == AGES_RIGVM_ELEMENT_CURVE;
    }

    ages::anim::AssetBuilder b(host);
    const uint32_t body = static_cast<uint32_t>(sizeof(ages_rigvm_hierarchy_header) - sizeof(ages_asset_header));
    const uint32_t body_at = b.append(nullptr, body, 8);
    ages_rigvm_hierarchy_header h = {};
    h.element_count = n;
    h.bone_count = bones;
    h.control_count = controls;
    h.curve_count = curves;
    h.elements_offset = b.append_array(records.data(), n);
    h.strings_offset = b.append_array(strings.data(), strings.size());
    h.strings_size = strings.size();
    if (b.ok()) memcpy(b.at(body_at), &h.element_count, body);
    return b.finish(AGES_ASSET_RIGVM_HIERARCHY, AGES_RIGVM_HIERARCHY_BLOB_VERSION, out);
}

ages_result hierarchy_open(const void* blob, uint64_t size, HierarchyView* out)
{
    const ages_result header_ok = ages::anim::asset_check(blob, size, AGES_ASSET_RIGVM_HIERARCHY,
                                                          AGES_RIGVM_HIERARCHY_BLOB_VERSION);
    if (header_ok != AGES_OK) return header_ok;
    if (size < sizeof(ages_rigvm_hierarchy_header)) return AGES_ERR_CORRUPT_DATA;
    const auto* h = static_cast<const ages_rigvm_hierarchy_header*>(blob);
    if (h->element_count == 0 || h->element_count > AGES_RIGVM_MAX_ELEMENTS) return AGES_ERR_CORRUPT_DATA;
    const auto* elements = ages::anim::asset_array<ages_rigvm_element_record>(blob, size, h->elements_offset,
                                                                              h->element_count);
    const char* strings = ages::anim::asset_array<char>(blob, size, h->strings_offset, h->strings_size);
    if (!elements || !strings || h->strings_size == 0 || strings[h->strings_size - 1] != 0) {
        return AGES_ERR_CORRUPT_DATA;
    }
    uint32_t bones = 0, controls = 0, curves = 0;
    for (uint32_t i = 0; i < h->element_count; ++i) {
        if (!valid_element(elements, i) || elements[i].name_offset >= h->strings_size) return AGES_ERR_CORRUPT_DATA;
        bones += elements[i].kind == AGES_RIGVM_ELEMENT_BONE;
        controls += elements[i].kind == AGES_RIGVM_ELEMENT_CONTROL;
        curves += elements[i].kind == AGES_RIGVM_ELEMENT_CURVE;
    }
    if (bones != h->bone_count || controls != h->control_count || curves != h->curve_count) {
        return AGES_ERR_CORRUPT_DATA;
    }
    *out = HierarchyView{h, elements, strings};
    return AGES_OK;
}

uint64_t hierarchy_bytes(const HierarchyView& view)
{
    const uint64_t n = view.header->element_count;
    return 4 * n * sizeof(ages_transform) + align16(n * sizeof(uint32_t)) + 2 * align16(n);
}

void hierarchy_init(Hierarchy::Data& d, const HierarchyView& view, void* memory)
{
    const uint32_t n = view.header->element_count;
    uint8_t* at = static_cast<uint8_t*>(memory);
    d.view = view;
    d.local = reinterpret_cast<ages_transform*>(at);
    d.model = d.local + n;
    d.value = d.model + n;
    d.initial_model = d.value + n;
    at += 4ull * n * sizeof(ages_transform);
    d.by_name = reinterpret_cast<uint32_t*>(at);
    at += align16(uint64_t(n) * sizeof(uint32_t));
    d.flags = at;
    d.mark = at + align16(n);

    for (uint32_t i = 0; i < n; ++i) {  // insertion sort: instance create only
        const uint64_t key = sort_key(view.elements[i]);
        uint32_t j = i;
        while (j > 0 && sort_key(view.elements[d.by_name[j - 1]]) > key) {
            d.by_name[j] = d.by_name[j - 1];
            --j;
        }
        d.by_name[j] = i;
    }
    hierarchy_reset(d);
}

void hierarchy_reset(Hierarchy::Data& d)
{
    for (uint32_t i = 0; i < d.view.header->element_count; ++i) {
        const ages_rigvm_element_record& e = d.view.elements[i];
        d.value[i] = e.initial_value;
        d.local[i] = e.kind == AGES_RIGVM_ELEMENT_CONTROL
                         ? compose(e.initial_local, value_transform(e.control_type, e.initial_value))
                         : e.initial_local;
        d.model[i] = e.parent < 0 ? d.local[i] : compose(d.model[e.parent], d.local[i]);
        d.initial_model[i] = d.model[i];
        d.flags[i] = AGES_RIGVM_LOCAL_VALID | AGES_RIGVM_MODEL_VALID;
    }
}

void hierarchy_resolve(Hierarchy::Data& d)
{
    Hierarchy h;
    h.data = &d;
    for (uint32_t i = 0; i < d.view.header->element_count; ++i) {
        h.model(static_cast<int32_t>(i));
        h.local(static_cast<int32_t>(i));
    }
}

void hierarchy_set_pose(Hierarchy::Data& d, const ages_transform* bones, const float* curves)
{
    hierarchy_resolve(d);
    uint32_t bone = 0, curve = 0;
    for (uint32_t i = 0; i < d.view.header->element_count; ++i) {
        const int32_t kind = d.view.elements[i].kind;
        if (kind == AGES_RIGVM_ELEMENT_BONE) d.local[i] = bones[bone++];
        else if (kind == AGES_RIGVM_ELEMENT_CURVE && curves) d.value[i].pos.x = curves[curve++];
        d.flags[i] = AGES_RIGVM_LOCAL_VALID;
    }
}

void hierarchy_get_pose(Hierarchy::Data& d, ages_transform* bones, float* curves)
{
    Hierarchy h;
    h.data = &d;
    uint32_t bone = 0, curve = 0;
    for (uint32_t i = 0; i < d.view.header->element_count; ++i) {
        const int32_t kind = d.view.elements[i].kind;
        if (kind == AGES_RIGVM_ELEMENT_BONE) bones[bone++] = h.local(static_cast<int32_t>(i));
        else if (kind == AGES_RIGVM_ELEMENT_CURVE && curves) curves[curve++] = d.value[i].pos.x;
    }
}

/* ---- Hierarchy -------------------------------------------------------------- */

int32_t Hierarchy::find(uint32_t kind_, uint32_t name_id) const
{
    const uint64_t key = (static_cast<uint64_t>(kind_) << 32) | name_id;
    uint32_t lo = 0, hi = data->view.header->element_count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const uint64_t at = sort_key(data->view.elements[data->by_name[mid]]);
        if (at == key) return static_cast<int32_t>(data->by_name[mid]);
        if (at < key) lo = mid + 1;
        else hi = mid;
    }
    return -1;
}

uint32_t Hierarchy::count() const { return data->view.header->element_count; }
int32_t Hierarchy::kind(int32_t e) const { return data->view.elements[e].kind; }
int32_t Hierarchy::parent(int32_t e) const { return data->view.elements[e].parent; }
uint32_t Hierarchy::name_id(int32_t e) const { return data->view.elements[e].name_id; }

// Recursion is bounded by the element count; each level is resolved once.
ages_transform Hierarchy::model(int32_t e)
{
    if (!(data->flags[e] & AGES_RIGVM_MODEL_VALID)) {
        const int32_t p = parent(e);
        data->model[e] = p < 0 ? data->local[e] : compose(model(p), data->local[e]);
        data->flags[e] |= AGES_RIGVM_MODEL_VALID;
    }
    return data->model[e];
}

ages_transform Hierarchy::local(int32_t e)
{
    if (!(data->flags[e] & AGES_RIGVM_LOCAL_VALID)) {
        const int32_t p = parent(e);
        data->local[e] = p < 0 ? data->model[e] : relative(data->model[e], model(p));
        data->flags[e] |= AGES_RIGVM_LOCAL_VALID;
    }
    return data->local[e];
}

ages_transform Hierarchy::initial_local(int32_t e) const
{
    const ages_rigvm_element_record& r = data->view.elements[e];
    if (r.kind != AGES_RIGVM_ELEMENT_CONTROL) return r.initial_local;
    return compose(r.initial_local, value_transform(r.control_type, r.initial_value));
}

ages_transform Hierarchy::initial_model(int32_t e) const { return data->initial_model[e]; }

void Hierarchy::set_local(int32_t e, const ages_transform& value)
{
    const bool has_children = mark_descendants(*data, e);
    if (has_children) {
        // Resolve every descendant's local before the element moves under them.
        for (uint32_t j = static_cast<uint32_t>(e) + 1; j < count(); ++j) {
            if (data->mark[j]) local(static_cast<int32_t>(j));
        }
        for (uint32_t j = static_cast<uint32_t>(e) + 1; j < count(); ++j) {
            if (data->mark[j]) data->flags[j] = AGES_RIGVM_LOCAL_VALID;
        }
    }
    const ages_rigvm_element_record& r = data->view.elements[e];
    data->local[e] = value;
    if (r.kind == AGES_RIGVM_ELEMENT_CONTROL) {
        data->value[e] = apply_limits(r, local_to_value(r.control_type, value, r.initial_local, data->value[e]));
        data->local[e] = compose(r.initial_local, value_transform(r.control_type, data->value[e]));
    }
    data->flags[e] = AGES_RIGVM_LOCAL_VALID;
}

void Hierarchy::set_model(int32_t e, const ages_transform& value, bool propagate)
{
    const int32_t p = parent(e);
    if (propagate) {
        set_local(e, p < 0 ? value : relative(value, model(p)));
        return;
    }
    // Keep every descendant where it is: fix their model transforms first.
    const bool has_children = mark_descendants(*data, e);
    if (has_children) {
        for (uint32_t j = static_cast<uint32_t>(e) + 1; j < count(); ++j) {
            if (data->mark[j]) model(static_cast<int32_t>(j));
        }
    }
    set_local(e, p < 0 ? value : relative(value, model(p)));
    if (has_children) {
        mark_descendants(*data, e);
        for (uint32_t j = static_cast<uint32_t>(e) + 1; j < count(); ++j) {
            if (!data->mark[j]) continue;
            // set_local only cleared the model bit; the stored matrix is unchanged.
            data->flags[j] = parent(static_cast<int32_t>(j)) == e ? AGES_RIGVM_MODEL_VALID
                                                                  : (AGES_RIGVM_LOCAL_VALID | AGES_RIGVM_MODEL_VALID);
        }
    }
}

float Hierarchy::curve(int32_t e) const { return data->value[e].pos.x; }
void Hierarchy::set_curve(int32_t e, float v) { data->value[e].pos.x = v; }
ages_transform Hierarchy::control_value(int32_t e) const { return data->value[e]; }

void Hierarchy::set_control_value(int32_t e, const ages_transform& v)
{
    const ages_rigvm_element_record& r = data->view.elements[e];
    const ages_transform limited = apply_limits(r, v);
    set_local(e, compose(r.initial_local, value_transform(r.control_type, limited)));
    data->value[e] = limited;
}

}  // namespace rigvm
}  // namespace ages
