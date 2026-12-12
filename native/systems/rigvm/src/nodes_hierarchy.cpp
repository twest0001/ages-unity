// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Element, control, curve, variable and time nodes.
#include "ages/animcore/transform.hpp"
#include "ages/rigvm/vm.hpp"

namespace ages {
namespace rigvm {
namespace {

using ages::anim::quat_slerp;

// The element named by an ITEM pin, or -1 with a warning.
int32_t resolve(const Node& n, uint32_t pin)
{
    const ages_rigvm_item_ref ref = n.get<ages_rigvm_item_ref>(pin);
    const int32_t e = n.ex->hierarchy->find(ref.kind, ref.name_id);
    if (e < 0) n.ex->warnings |= AGES_RIGVM_WARN_MISSING_ELEMENT;
    return e;
}

ages_transform identity()
{
    return ages::anim::Transform().to_ages();
}

// operands: kind, name, item
void item(const Node& n)
{
    n.set<ages_rigvm_item_ref>(2, ages_rigvm_item_ref{n.get<uint32_t>(0), n.get<uint32_t>(1)});
}

// operands: item, space, initial, transform
void get_transform(const Node& n)
{
    const int32_t e = resolve(n, 0);
    ages_transform out = identity();
    if (e >= 0) {
        const bool model = n.get<int32_t>(1) == AGES_RIGVM_SPACE_MODEL;
        Hierarchy& h = *n.ex->hierarchy;
        if (n.get<uint32_t>(2)) out = model ? h.initial_model(e) : h.initial_local(e);
        else out = model ? h.model(e) : h.local(e);
    }
    n.set<ages_transform>(3, out);
}

// operands: item, space, value, weight, propagate
void set_transform(const Node& n)
{
    const int32_t e = resolve(n, 0);
    const float weight = n.get<float>(3);
    if (e < 0 || !(weight > 0.0f)) return;
    const bool model = n.get<int32_t>(1) == AGES_RIGVM_SPACE_MODEL;
    Hierarchy& h = *n.ex->hierarchy;
    ages_transform value = n.get<ages_transform>(2);
    if (weight < 1.0f) {
        const ages_transform from = model ? h.model(e) : h.local(e);
        value.rot = quat_slerp(from.rot, value.rot, weight);
        value.pos = dmath::lerp(from.pos, value.pos, weight);
        value.scale = dmath::lerp(from.scale, value.scale, weight);
    }
    if (model) h.set_model(e, value, n.get<uint32_t>(4) != 0);
    else h.set_local(e, value);
}

// operands: item, parent
void get_parent(const Node& n)
{
    const int32_t e = resolve(n, 0);
    ages_rigvm_item_ref out = {0, 0};
    if (e >= 0) {
        const int32_t p = n.ex->hierarchy->parent(e);
        if (p >= 0) {
            out.kind = static_cast<uint32_t>(n.ex->hierarchy->kind(p));
            // Name ids live in the hierarchy asset.
            out.name_id = n.ex->hierarchy->name_id(p);
        }
    }
    n.set<ages_rigvm_item_ref>(1, out);
}

// A control value is laid out as ages_rigvm_element_desc.initial_value.
void get_control_float(const Node& n)  // operands: item, value
{
    const int32_t e = resolve(n, 0);
    n.set<float>(1, e < 0 ? 0.0f : n.ex->hierarchy->control_value(e).pos.x);
}

void set_control_float(const Node& n)  // operands: item, value
{
    const int32_t e = resolve(n, 0);
    if (e < 0) return;
    ages_transform value = n.ex->hierarchy->control_value(e);
    value.pos.x = n.get<float>(1);
    n.ex->hierarchy->set_control_value(e, value);
}

void get_control_vec3(const Node& n)  // operands: item, value
{
    const int32_t e = resolve(n, 0);
    n.set<ages_vec3>(1, e < 0 ? ages_vec3{0.0f, 0.0f, 0.0f} : n.ex->hierarchy->control_value(e).pos);
}

void set_control_vec3(const Node& n)  // operands: item, value
{
    const int32_t e = resolve(n, 0);
    if (e < 0) return;
    ages_transform value = n.ex->hierarchy->control_value(e);
    value.pos = n.get<ages_vec3>(1);
    n.ex->hierarchy->set_control_value(e, value);
}

void get_curve(const Node& n)  // operands: item, value
{
    const int32_t e = resolve(n, 0);
    n.set<float>(1, e < 0 ? 0.0f : n.ex->hierarchy->curve(e));
}

void set_curve(const Node& n)  // operands: item, value
{
    const int32_t e = resolve(n, 0);
    if (e >= 0) n.ex->hierarchy->set_curve(e, n.get<float>(1));
}

void delta_time(const Node& n) { n.set<float>(0, n.ex->delta_time); }
void absolute_time(const Node& n) { n.set<float>(0, static_cast<float>(n.ex->time)); }

#define IN_(name, type) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_INPUT, 0, {}}
#define LIT_(name, type) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_INPUT, AGES_RIGVM_PIN_LITERAL_ONLY, {}}
#define OUT_(name, type) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_OUTPUT, 0, {}}
#define EXEC_IN_ {"exec", AGES_RIGVM_TYPE_EXEC, AGES_RIGVM_PIN_INPUT, 0, {}}
#define EXEC_OUT_ {"then", AGES_RIGVM_TYPE_EXEC, AGES_RIGVM_PIN_OUTPUT, 0, {}}

const PinDef kItem[] = {LIT_("kind", INT), LIT_("name", NAME), OUT_("item", ITEM)};
const PinDef kGetTransform[] = {IN_("item", ITEM), IN_("space", INT), IN_("initial", BOOL),
                                OUT_("transform", TRANSFORM)};
const PinDef kSetTransform[] = {EXEC_IN_,
                                IN_("item", ITEM),
                                IN_("space", INT),
                                IN_("value", TRANSFORM),
                                {"weight", AGES_RIGVM_TYPE_FLOAT, AGES_RIGVM_PIN_INPUT, 0, {AGES_RIGVM_F(1.0f)}},
                                {"propagate", AGES_RIGVM_TYPE_BOOL, AGES_RIGVM_PIN_INPUT, 0, {1}},
                                EXEC_OUT_};
const PinDef kParent[] = {IN_("item", ITEM), OUT_("parent", ITEM)};
const PinDef kGetFloat[] = {IN_("item", ITEM), OUT_("value", FLOAT)};
const PinDef kSetFloat[] = {EXEC_IN_, IN_("item", ITEM), IN_("value", FLOAT), EXEC_OUT_};
const PinDef kGetVec3[] = {IN_("item", ITEM), OUT_("value", VEC3)};
const PinDef kSetVec3[] = {EXEC_IN_, IN_("item", ITEM), IN_("value", VEC3), EXEC_OUT_};
const PinDef kTime[] = {OUT_("seconds", FLOAT)};
// var.get and var.set have no function: the compiler turns them into operands in
// external memory (node desc `arg` = variable index) and a COPY.
const PinDef kVarGet[] = {{"value", AGES_RIGVM_TYPE_GENERIC, AGES_RIGVM_PIN_OUTPUT, 0, {}}};
const PinDef kVarSet[] = {EXEC_IN_, {"value", AGES_RIGVM_TYPE_GENERIC, AGES_RIGVM_PIN_INPUT, 0, {}}, EXEC_OUT_};

#define NODE(name, category, flags, pins, fn) \
    {name, category, flags, 0, pins, static_cast<uint32_t>(sizeof(pins) / sizeof(pins[0])), fn}

const NodeDef kNodes[] = {
    NODE("rig.item", "Rig", 0, kItem, item),
    NODE("rig.get_transform", "Rig/Transform", 0, kGetTransform, get_transform),
    NODE("rig.set_transform", "Rig/Transform", AGES_RIGVM_NODE_MUTABLE, kSetTransform, set_transform),
    NODE("rig.get_parent", "Rig", 0, kParent, get_parent),
    NODE("rig.get_control_float", "Rig/Control", 0, kGetFloat, get_control_float),
    NODE("rig.set_control_float", "Rig/Control", AGES_RIGVM_NODE_MUTABLE, kSetFloat, set_control_float),
    NODE("rig.get_control_vec3", "Rig/Control", 0, kGetVec3, get_control_vec3),
    NODE("rig.set_control_vec3", "Rig/Control", AGES_RIGVM_NODE_MUTABLE, kSetVec3, set_control_vec3),
    NODE("rig.get_curve", "Rig/Curve", 0, kGetFloat, get_curve),
    NODE("rig.set_curve", "Rig/Curve", AGES_RIGVM_NODE_MUTABLE, kSetFloat, set_curve),
    NODE("time.delta", "Time", 0, kTime, delta_time),
    NODE("time.absolute", "Time", 0, kTime, absolute_time),
    NODE("var.get", "Variables", AGES_RIGVM_NODE_GENERIC, kVarGet, nullptr),
    NODE("var.set", "Variables", AGES_RIGVM_NODE_GENERIC | AGES_RIGVM_NODE_MUTABLE, kVarSet, nullptr),
};

}  // namespace

NodeTable hierarchy_nodes()
{
    return NodeTable{kNodes, static_cast<uint32_t>(sizeof(kNodes) / sizeof(kNodes[0]))};
}

}  // namespace rigvm
}  // namespace ages
