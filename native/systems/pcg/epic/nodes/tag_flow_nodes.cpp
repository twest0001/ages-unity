// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGAddTag.cpp, PCGFilterByTag.cpp,
//   ControlFlow/PCGBranch.cpp, ControlFlow/PCGSwitch.cpp, Private/Helpers/PCGHelpers.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Tags, and the nodes that choose which way data flows.
#include <string.h>

#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

// SWITCH options match ignoring ASCII case, as the original compares strings.
// compile.cpp (static choice) and the SWITCH node use the same rule.
bool same_text_ignoring_case(const char* a, const char* b) {
    for (;; ++a, ++b) {
        unsigned char x = static_cast<unsigned char>(*a), y = static_cast<unsigned char>(*b);
        if (x >= 'A' && x <= 'Z') x = static_cast<unsigned char>(x + 32);
        if (y >= 'A' && y <= 'Z') y = static_cast<unsigned char>(y + 32);
        if (x != y) return false;
        if (x == 0) return true;
    }
}

constexpr uint32_t kAnyData = 0xFFFFFFFFu;

uint32_t list_mode(uint32_t tokenize_on_whitespace) { return tokenize_on_whitespace ? LIST_SPLIT_SPACE : LIST_TRIM; }

/* ---- ADD_TAGS ---------------------------------------------------------------- */
constexpr PinSpec kAddTagsPins[] = {pin_in("In", kAnyData), pin_out("Out", kAnyData)};
const ages_pcg_add_tags_settings kAddTagsDefaults = {AGES_PCG_NONE, AGES_PCG_NONE, AGES_PCG_NONE, 0};

bool validate_add_tags(const void*, const Strings&, DiagSink&) { return true; }

// prefix + name + suffix, the suffix going before a ":value".
bool decorate(const char* tag, const char* prefix, const char* suffix, char* out, size_t cap)
{
    const char* value = strchr(tag, ':');
    const size_t name = value ? size_t(value - tag) : strlen(tag);
    const char* parts[4] = {prefix, tag, suffix, value ? value : ""};
    const size_t sizes[4] = {strlen(prefix), name, strlen(suffix), value ? strlen(value) : 0};
    size_t at = 0;
    for (int i = 0; i < 4; ++i) {
        if (sizes[i] >= cap - at) return false;
        memcpy(out + at, parts[i], sizes[i]);
        at += sizes[i];
    }
    out[at] = 0;
    return true;
}

Step run_add_tags(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_add_tags_settings>(ctx);
    const char* prefix = ctx.strings->at(s.prefix);
    const char* suffix = ctx.strings->at(s.suffix);
    if (!prefix) prefix = "";
    if (!suffix) suffix = "";
    TagList added;
    bool full = false;
    const bool read = each_listed(ctx.strings->at(s.tags), list_mode(s.tokenize_on_whitespace), [&](const char* tag) {
        char text[512];
        if (!decorate(tag, prefix, suffix, text, sizeof text)) return false;
        full = !added.add(ctx.strings->intern(text)) || full;
        return true;
    });
    if (!read) return fail(ctx, "a tag is too long");

    for (uint32_t i = 0; i < item_count(ctx, 0); ++i) {
        Data* source = ctx.inputs[0].items[i];
        PcgData* out = added.count ? data_clone(source) : nullptr;
        if (!out) {
            if (added.count) return out_of_memory(ctx);
            if (!ctx.out->publish(0, source)) return out_of_memory(ctx);
            continue;
        }
        out->tags = source->tags;
        for (uint32_t t = 0; t < added.count; ++t) full = !out->tags.add(added.ids[t]) || full;
        if (!publish(ctx, 0, out)) return out_of_memory(ctx);
    }
    if (full) warn(ctx, "some tags were dropped: a data item holds a limited number");
    return Step::Done;
}

/* ---- FILTER_BY_TAG ----------------------------------------------------------- */
constexpr PinSpec kFilterTagPins[] = {pin_in("In", kAnyData), pin_out("Inside Filter", kAnyData),
                                      pin_out("Outside Filter", kAnyData)};
const ages_pcg_filter_by_tag_settings kFilterTagDefaults = {AGES_PCG_TAGFILTER_KEEP_TAGGED, AGES_PCG_STRMATCH_EQUAL,
                                                            AGES_PCG_NONE, 0};

bool validate_filter_tag(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_filter_by_tag_settings*>(p);
    return check_enum(diag, s.operation, AGES_PCG_TAGFILTER_REMOVE_TAGGED, "operation") &&
           check_enum(diag, s.match, AGES_PCG_STRMATCH_MATCHES, "match");
}

bool tag_matches(const TaskCtx& ctx, uint32_t id, const char* wanted, uint32_t match)
{
    const char* text = ctx.strings->text(id);
    if (match == AGES_PCG_STRMATCH_EQUAL)
        return id == name_hash(wanted) || (text && compare_no_case(text, wanted) == 0);
    if (!text) return false;
    return match == AGES_PCG_STRMATCH_SUBSTRING ? contains_no_case(text, wanted) : matches_wildcard(text, wanted);
}

Step run_filter_tag(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_filter_by_tag_settings>(ctx);
    const bool keep_tagged = s.operation == AGES_PCG_TAGFILTER_KEEP_TAGGED;
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i) {
        Data* source = ctx.inputs[0].items[i];
        bool tagged = false;
        each_listed(ctx.strings->at(s.tags), list_mode(s.tokenize_on_whitespace), [&](const char* wanted) {
            for (uint32_t t = 0; !tagged && t < source->tags.count; ++t)
                tagged = tag_matches(ctx, source->tags.ids[t], wanted, s.match);
            return true;
        });
        if (!ctx.out->publish(keep_tagged == tagged ? 0 : 1, source)) return out_of_memory(ctx);
    }
    return Step::Done;
}

/* ---- BRANCH ------------------------------------------------------------------ */
constexpr PinSpec kBranchPins[] = {pin_in("In", kAnyData), pin_out("Output A", kAnyData),
                                   pin_out("Output B", kAnyData)};
const ages_pcg_branch_settings kBranchDefaults = {0, 0};

// Everything goes to output `chosen`; the others are marked as never fed.
Step send(TaskCtx& ctx, uint32_t chosen, uint32_t outputs)
{
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i)
        if (!ctx.out->publish(chosen, ctx.inputs[0].items[i])) return out_of_memory(ctx);
    for (uint32_t pin = 0; pin < outputs; ++pin)
        if (pin != chosen) ctx.out->deactivate(pin);
    return Step::Done;
}

Step run_branch(TaskCtx& ctx, uint32_t)
{
    return send(ctx, settings<ages_pcg_branch_settings>(ctx).output_to_b ? 1 : 0, 2);
}

/* ---- SWITCH ------------------------------------------------------------------ */
constexpr uint32_t kMaxOptions = 62;
constexpr PinSpec kSwitchPins[] = {pin_in("In", kAnyData), pin_out("Default", kAnyData)};
const ages_pcg_switch_settings kSwitchDefaults = {0, 0, AGES_PCG_SWITCH_INTEGER, 0, AGES_PCG_NONE};

bool validate_switch(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_switch_settings*>(p);
    if (!check_enum(diag, s.selection_mode, AGES_PCG_SWITCH_STRING, "selection_mode")) return false;
    if (s.option_count > kMaxOptions) return bad_setting(diag, "option_count");
    return !s.option_count || check_array(strings, s.options_offset, s.option_count, 4, 4, diag, "options_offset");
}

uint32_t switch_pins(const void* p, PinSpec* out, uint32_t cap)
{
    const auto& s = *static_cast<const ages_pcg_switch_settings*>(p);
    const uint32_t options = s.option_count < kMaxOptions ? s.option_count : kMaxOptions;
    uint32_t n = 0;
    if (cap < options + 2) return 0;
    out[n++] = kSwitchPins[0];
    // Option pins carry whatever labels the graph gives them: matched in order.
    for (uint32_t i = 0; i < options; ++i) out[n++] = PinSpec{0, AGES_PCG_PIN_OUT, kAnyData, 0};
    out[n++] = kSwitchPins[1];
    return n;
}

Step run_switch(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_switch_settings>(ctx);
    const uint32_t options = s.option_count < kMaxOptions ? s.option_count : kMaxOptions;
    const void* values = ctx.strings->data(s.options_offset, uint64_t(options) * 4, 4);
    uint32_t chosen = options;  // Default
    for (uint32_t i = 0; values && i < options && chosen == options; ++i) {
        uint32_t value;
        memcpy(&value, static_cast<const uint8_t*>(values) + 4 * i, 4);
        if (s.selection_mode == AGES_PCG_SWITCH_STRING) {
            // Ignoring ASCII case, as the original does and as the runtime's
            // compile-time culling compares it.
            const char* a = ctx.strings->at(value);
            const char* b = ctx.strings->at(s.string_selection);
            if (a && b && same_text_ignoring_case(a, b)) chosen = i;
        } else if (int32_t(value) == s.integer_selection) {
            chosen = i;
        }
    }
    return send(ctx, chosen, options + 1);
}

}  // namespace

void add_tag_flow_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_ADD_TAGS, "AddTags", 0, kAddTagsPins);
    k.settings_size = sizeof kAddTagsDefaults;
    k.default_settings = &kAddTagsDefaults;
    k.validate = &validate_add_tags;
    k.run_slice = &run_add_tags;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_FILTER_BY_TAG, "FilterByTag", 0, kFilterTagPins);
    k.settings_size = sizeof kFilterTagDefaults;
    k.default_settings = &kFilterTagDefaults;
    k.validate = &validate_filter_tag;
    k.run_slice = &run_filter_tag;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_BRANCH, "Branch", NODE_CONTROL_FLOW, kBranchPins);
    k.settings_size = sizeof kBranchDefaults;
    k.default_settings = &kBranchDefaults;
    k.run_slice = &run_branch;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_SWITCH, "Switch", NODE_CONTROL_FLOW | NODE_DYNAMIC_PINS, kSwitchPins);
    k.settings_size = sizeof kSwitchDefaults;
    k.default_settings = &kSwitchDefaults;
    k.validate = &validate_switch;
    k.pins_for = &switch_pins;
    k.run_slice = &run_switch;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
