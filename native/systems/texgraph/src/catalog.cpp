// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The node catalogue: static tables made from ages_tg_catalog.def.
#include "tg_internal.hpp"

namespace ages {
namespace tg {
namespace {

struct OpDef {
    const char* name;
    const char* kernel;
    const char* display;
    const char* category;
    int32_t channels_rule;
    uint32_t flags;
};

const OpDef kOps[OP_COUNT] = {
#define AGES_TG_OP(op, d, cat, ch, f) {"ages.tg." #op, "tg_" #op, d, cat, ch, f},
#include "ages/ages_tg_catalog.def"
};

const PinDef kPins[] = {
#define AGES_TG_IN(op, s, k, d, t, x, y, z, w, f) \
    {OP_##op, AGES_TG_PIN_INPUT, s, #k, d, AGES_TG_TYPE_##t, {x, y, z, w}, 0, 0, nullptr, f},
#define AGES_TG_PARAM(op, s, k, d, t, x, y, z, w, mn, mx, e, f) \
    {OP_##op, AGES_TG_PIN_PARAM, s, #k, d, AGES_TG_TYPE_##t, {x, y, z, w}, mn, mx, #e, f},
#include "ages/ages_tg_catalog.def"
};
constexpr uint32_t kPinCount = uint32_t(sizeof(kPins) / sizeof(kPins[0]));

struct EnumValueDef {
    const char* enum_key;
    int32_t value;
    const char* key;
    const char* display;
};

const EnumValueDef kEnumValues[] = {
#define AGES_TG_ENUM_VALUE(e, v, k, d) {#e, v, #k, d},
#include "ages/ages_tg_catalog.def"
};
constexpr uint32_t kEnumValueCount = uint32_t(sizeof(kEnumValues) / sizeof(kEnumValues[0]));

uint32_t enum_id_of(const char* key)
{
    if (!key || !strcmp(key, "none")) return 0;
    return ages_name_id(key);
}

}  // namespace

void Catalog::build()
{
    for (uint32_t op = 0; op < OP_COUNT; ++op) {
        const OpDef& d = kOps[op];
        OpEntry& e = ops[op];
        e.name = d.name;
        e.display = d.display;
        e.category = d.category;
        e.kernel = (op == OP_image || op == OP_host_material) ? "" : d.kernel;
        e.channels_rule = d.channels_rule;
        e.flags = d.flags;
        e.kind_id = ages_name_id(d.name);
        e.kernel_id = e.kernel[0] ? ages_name_id(e.kernel) : 0;
        e.first_pin = 0;
        e.input_count = 0;
        e.param_count = 0;
        // The .def keeps each op's pins together: inputs by slot, then params.
        for (uint32_t i = 0; i < kPinCount; ++i) {
            if (kPins[i].op != op) continue;
            if (e.input_count + e.param_count == 0) e.first_pin = i;
            if (kPins[i].pin_class == AGES_TG_PIN_INPUT) ++e.input_count;
            else ++e.param_count;
        }
    }
}

uint32_t Catalog::find(uint32_t kind_id) const
{
    for (uint32_t op = 0; op < OP_COUNT; ++op)
        if (ops[op].kind_id == kind_id) return op;
    return OP_COUNT;
}

const PinDef& Catalog::pin(uint32_t op, uint32_t index) const { return kPins[ops[op].first_pin + index]; }

ages_result catalog_op_info(const Catalog& c, uint32_t op, ages_tg_op_info* out)
{
    if (op >= OP_COUNT || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const OpEntry& e = c.ops[op];
    out->size = sizeof(*out);
    out->version = AGES_TG_OP_INFO_VERSION;
    out->kind_id = e.kind_id;
    out->op_version = kOpVersion;
    out->input_count = e.input_count;
    out->param_count = e.param_count;
    out->flags = e.flags;
    out->channels_rule = e.channels_rule;
    out->name = e.name;
    out->display_name = e.display;
    out->category = e.category;
    out->description = "";
    out->kernel_name = e.kernel;
    return AGES_OK;
}

ages_result catalog_pin_info(const Catalog& c, uint32_t op, uint32_t pin, ages_tg_pin_info* out)
{
    if (op >= OP_COUNT || !out || out->size < sizeof(*out) || pin > c.pin_count(op)) return AGES_ERR_INVALID_ARG;
    memset(static_cast<void*>(out), 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_TG_PIN_INFO_VERSION;
    out->description = "";
    if (pin == c.pin_count(op)) {
        out->name = "out";
        out->display_name = "Output";
        out->name_id = ages_name_id("out");
        out->type = AGES_TG_TYPE_IMAGE;
        out->pin_class = AGES_TG_PIN_OUTPUT;
        return AGES_OK;
    }
    const PinDef& p = c.pin(op, pin);
    out->name = p.key;
    out->display_name = p.display;
    out->name_id = ages_name_id(p.key);
    out->type = p.type;
    out->pin_class = p.pin_class;
    out->enum_id = enum_id_of(p.enum_key);
    out->flags = p.flags;
    memcpy(out->def_value, p.def, sizeof(out->def_value));
    out->min_value = p.min_value;
    out->max_value = p.max_value;
    return AGES_OK;
}

ages_result catalog_enum_entries(uint32_t enum_id, uint32_t first, uint32_t count, ages_tg_enum_entry* out,
                                 uint32_t* out_total)
{
    if (!out_total || (count && !out)) return AGES_ERR_INVALID_ARG;
    uint32_t total = 0;
    for (uint32_t i = 0; i < kEnumValueCount; ++i)
        if (enum_id_of(kEnumValues[i].enum_key) == enum_id) ++total;
    if (!total) return AGES_ERR_NOT_FOUND;
    *out_total = total;
    if (first > total || count > total - first) return AGES_ERR_INVALID_ARG;
    uint32_t at = 0, written = 0;
    for (uint32_t i = 0; i < kEnumValueCount && written < count; ++i) {
        const EnumValueDef& v = kEnumValues[i];
        if (enum_id_of(v.enum_key) != enum_id) continue;
        if (at++ < first) continue;
        out[written].value = v.value;
        out[written].name_id = ages_name_id(v.key);
        out[written].name = v.key;
        out[written].display_name = v.display;
        ++written;
    }
    return AGES_OK;
}

}  // namespace tg
}  // namespace ages
