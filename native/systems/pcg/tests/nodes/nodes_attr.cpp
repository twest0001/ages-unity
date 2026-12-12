// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.node_<kind>: golden output of the attribute, maths, tag and control flow
// nodes on small fixed inputs, with default settings and each enum value.
// Rewrite the golden files with AGES_UPDATE_GOLDEN=1 and review the diff.
#include "golden_support.hpp"

using namespace pcg_test;

namespace {

// Points with one attribute of each kind the comparisons take.
PointData* items(Harness& h)
{
    PointData* d = h.points({at(0, 0, 0, 0.5, 0.25f, 1), at(1, 0, 0, 0.5, 0.5f, 2), at(2, 0, 0, 0.5, 0.75f, 3),
                             at(3, 0, 0, 0.5, 1.0f, 4)});
    h.attribute(d, "Weight", {1, 2, 3, 4});
    h.attribute(d, "Other", {4, 2, 2, 8});
    const int32_t text = d->elements.create(h.id("Text"), AGES_PCG_ATTR_STRING, value_default(AGES_PCG_ATTR_STRING));
    CHECK(text >= 0);
    const char* words[] = {"Oak", "oak tree", "Pine", "birch"};
    for (uint32_t i = 0; i < 4; ++i) {
        Value v = value_default(AGES_PCG_ATTR_STRING);
        v.u = h.id(words[i]);
        CHECK(d->elements.set(text, i, v, d->frame));
    }
    return d;
}

ages_pcg_constant text_constant(Harness& h, const char* text)
{
    const uint32_t at = h.str(text);
    ages_pcg_constant c = {};
    c.offset = h.put(&at, sizeof at);
    c.type = AGES_PCG_ATTR_STRING;
    return c;
}

void attribute_filter()
{
    Golden g;
    Harness h;
    PointData* in = items(h);
    auto base = defaults<ages_pcg_attribute_filter_settings>(h, AGES_PCG_NODE_ATTRIBUTE_FILTER);
    g.add("default", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &base, {{in}}));
    base.target_sel = h.str("Weight");
    base.threshold.use_constant = 1;
    base.threshold.constant = h.constant(2);
    const char* ops[] = {"greater",  "greater or equal", "lesser",    "lesser or equal",
                         "equal",    "not equal",        "substring", "matches"};
    for (uint32_t op = 0; op <= AGES_PCG_FILTEROP_NOT_EQUAL; ++op) {
        auto s = base;
        s.op = op;
        g.add(ops[op], h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}}));
    }
    for (uint32_t op = AGES_PCG_FILTEROP_EQUAL; op <= AGES_PCG_FILTEROP_MATCHES; ++op) {
        auto s = base;
        s.op = op;
        s.target_sel = h.str("Text");
        s.threshold.constant = text_constant(h, op == AGES_PCG_FILTEROP_MATCHES ? "*K T*" : "OAK");
        g.add(std::string("text ") + ops[op], h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}}));
    }
    auto s = base;
    s.threshold.use_constant = 0;
    s.threshold.attribute_sel = h.str("Other");
    g.add("threshold from the input", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}}));
    s.threshold.attribute_sel = h.str("Limit");
    g.add("one threshold for all", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}, {h.param("Limit", {2.5})}}));
    g.add("threshold by index", h,
          h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}, {h.param("Limit", {0, 5, 0, 5})}}));
    g.add("threshold count mismatch", h,
          h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}, {h.param("Limit", {0, 5})}}));
    PointData* limits = h.points({at(1, 0, 0, 0.25, 1.0f, 9), at(3, 0, 0, 0.25, 1.0f, 10)});
    h.attribute(limits, "Limit", {1, 5});
    s.threshold.use_spatial_query = 1;
    g.add("threshold by position", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}, {limits}}));
    s = base;
    s.target_sel = h.str("Missing");
    g.add("missing attribute", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}}));
    s = base;
    s.generate_output_even_if_empty = 0;
    s.threshold.constant = h.constant(100);
    g.add("empty output left out", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{in}}));
    s = base;
    s.target_sel = h.str("Limit");
    g.add("attribute set", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER, &s, {{h.param("Limit", {1, 3, 5})}}));
    g.check("attribute_filter");
}

void attribute_filter_range()
{
    Golden g;
    Harness h;
    PointData* in = items(h);
    auto base = defaults<ages_pcg_attribute_filter_range_settings>(h, AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE);
    g.add("default", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE, &base, {{in}}));
    base.target_sel = h.str("Weight");
    base.min_threshold.use_constant = base.max_threshold.use_constant = 1;
    base.min_threshold.constant = h.constant(2);
    base.max_threshold.constant = h.constant(3);
    g.add("inclusive", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE, &base, {{in}}));
    auto s = base;
    s.min_threshold.inclusive = 0;
    g.add("minimum excluded", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE, &s, {{in}}));
    s = base;
    s.max_threshold.inclusive = 0;
    g.add("maximum excluded", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE, &s, {{in}}));
    s = base;
    s.max_threshold.use_constant = 0;
    s.max_threshold.attribute_sel = h.str("Other");
    g.add("maximum from the input", h, h.run(AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE, &s, {{in}}));
    g.check("attribute_filter_range");
}

void metadata_maths()
{
    Golden g;
    Harness h;
    PointData* in = items(h);
    auto base = defaults<ages_pcg_metadata_maths_settings>(h, AGES_PCG_NODE_METADATA_MATHS);
    base.input1_sel = h.str("Weight");
    base.output_sel = h.str("Out");
    const auto run = [&](const std::string& label, const ages_pcg_metadata_maths_settings& s, const Inputs& inputs) {
        g.add(label, h, h.run(AGES_PCG_NODE_METADATA_MATHS, &s, inputs));
    };
    Data* a = h.param("V", {-2.5, -0.5, 0, 1.5});
    Data* b = h.param("V", {2});
    Data* c = h.param("V", {0.75});
    auto s = defaults<ages_pcg_metadata_maths_settings>(h, AGES_PCG_NODE_METADATA_MATHS);
    run("default", s, {{a}, {b}});
    const int32_t unary[] = {AGES_PCG_MATH_SIGN,  AGES_PCG_MATH_FRAC, AGES_PCG_MATH_TRUNCATE, AGES_PCG_MATH_ROUND,
                             AGES_PCG_MATH_ABS,  AGES_PCG_MATH_FLOOR,    AGES_PCG_MATH_CEIL,
                             AGES_PCG_MATH_ONE_MINUS, AGES_PCG_MATH_INC, AGES_PCG_MATH_DEC,   AGES_PCG_MATH_NEGATE};
    for (const int32_t op : unary) {
        s.operation = uint32_t(op);
        run("unary " + std::to_string(op), s, {{a}});
    }
    s.operation = AGES_PCG_MATH_SQRT;
    run("square root", s, {{h.param("V", {0, 0.25, 2, 9})}});
    s.operation = AGES_PCG_MATH_ROUND;
    s.force_rounding_to_int = 1;
    run("round to integers", s, {{a}});
    s.force_rounding_to_int = 0;
    for (uint32_t op = AGES_PCG_MATH_ADD; op <= AGES_PCG_MATH_SET; ++op) {
        s.operation = op;
        run("binary " + std::to_string(op), s, {{a}, {b}});
    }
    for (uint32_t op = AGES_PCG_MATH_CLAMP; op <= AGES_PCG_MATH_ADD_MODULO; ++op) {
        s.operation = op;
        run("ternary " + std::to_string(op), s, {{a}, {c}, {b}});
    }

    auto p = base;
    run("attribute and constant", p, {{in}, {b}});
    p.input2_sel = h.str("Other");
    run("two attributes", p, {{in}, {in}});
    p.force_to_double = 1;
    p.input1_sel = h.str("$Seed");
    p.input2_sel = AGES_PCG_NONE;
    p.operation = AGES_PCG_MATH_DIVIDE;
    run("integers forced to double", p, {{in}, {h.param("V", {3})}});
    p = base;
    p.input1_sel = h.str("$Position");
    p.operation = AGES_PCG_MATH_MULTIPLY;
    run("vector by scalar", p, {{in}, {b}});
    p.output_sel = AGES_PCG_NONE;
    run("written back to the source property", p, {{in}, {b}});
    p = base;
    p.input1_sel = h.str("$Density");
    p.output_sel = AGES_PCG_NONE;
    const Result narrow = h.run(AGES_PCG_NODE_METADATA_MATHS, &p, {{in}, {b}});
    CHECK(!narrow.ok);  // a double does not fit $Density
    p = base;
    run("missing second operand passes through", p, {{in}});
    p.input1_sel = AGES_PCG_NONE;  // "@Last" of InA
    p.input2_sel = h.str("Weight");
    p.output_data_from_pin = h.str("InB");
    run("data from InB", p, {{b}, {in}});
    g.check("metadata_maths");
}

void create_attribute()
{
    Golden g;
    Harness h;
    PointData* in = items(h);
    auto s = defaults<ages_pcg_create_attribute_settings>(h, AGES_PCG_NODE_CREATE_ATTRIBUTE);
    s.output_name = h.id("Made");
    g.add("default value", h, h.run(AGES_PCG_NODE_CREATE_ATTRIBUTE, &s, {{in}}));
    s.value = h.constant(2.5);
    g.add("on every point", h, h.run(AGES_PCG_NODE_CREATE_ATTRIBUTE, &s, {{in}}));
    g.add("no input", h, h.run(AGES_PCG_NODE_CREATE_ATTRIBUTE, &s, {}));
    s.domain = AGES_PCG_DOMAIN_DATA;
    g.add("one per data", h, h.run(AGES_PCG_NODE_CREATE_ATTRIBUTE, &s, {{in}}));
    s.domain = AGES_PCG_DOMAIN_ELEMENTS;
    s.value = text_constant(h, "elm");
    h.id("elm");
    g.add("text", h, h.run(AGES_PCG_NODE_CREATE_ATTRIBUTE, &s, {{in}}));
    g.check("create_attribute");
}

PointData* tagged(Harness& h, const std::vector<const char*>& tags, int32_t seed)
{
    PointData* d = h.points({at(0, 0, 0, 0.5, 1.0f, seed)});
    for (const char* t : tags) h.tag(d, t);
    return d;
}

void add_tags()
{
    Golden g;
    Harness h;
    PointData* in = tagged(h, {"old"}, 1);
    auto s = defaults<ages_pcg_add_tags_settings>(h, AGES_PCG_NODE_ADD_TAGS);
    const Result none = h.run(AGES_PCG_NODE_ADD_TAGS, &s, {{in}});
    CHECK(none.out[0].size() == 1 && none.out[0][0] == in);
    g.add("default", h, none);
    s.tags = h.str(" a, b:2 ,,c d");
    g.add("tags", h, h.run(AGES_PCG_NODE_ADD_TAGS, &s, {{in}}));
    s.prefix = h.str("pre_");
    s.suffix = h.str("_post");
    g.add("prefix and suffix", h, h.run(AGES_PCG_NODE_ADD_TAGS, &s, {{in}}));
    s.tokenize_on_whitespace = 1;
    g.add("split on spaces", h, h.run(AGES_PCG_NODE_ADD_TAGS, &s, {{in}}));
    CHECK(in->tags.count == 1);  // the input is untouched
    g.check("add_tags");
}

void filter_by_tag()
{
    Golden g;
    Harness h;
    Data* a = tagged(h, {"Forest"}, 1);
    Data* b = tagged(h, {"forest_edge", "wet"}, 2);
    Data* c = tagged(h, {}, 3);
    auto s = defaults<ages_pcg_filter_by_tag_settings>(h, AGES_PCG_NODE_FILTER_BY_TAG);
    g.add("default", h, h.run(AGES_PCG_NODE_FILTER_BY_TAG, &s, {{a, b, c}}));
    const char* matches[] = {"equal", "substring", "matches"};
    for (uint32_t m = 0; m <= AGES_PCG_STRMATCH_MATCHES; ++m) {
        s.match = m;
        s.tags = h.str(m == AGES_PCG_STRMATCH_MATCHES ? "for*ge, dry" : "forest, dry");
        s.operation = AGES_PCG_TAGFILTER_KEEP_TAGGED;
        g.add(std::string("keep, ") + matches[m], h, h.run(AGES_PCG_NODE_FILTER_BY_TAG, &s, {{a, b, c}}));
        s.operation = AGES_PCG_TAGFILTER_REMOVE_TAGGED;
        g.add(std::string("remove, ") + matches[m], h, h.run(AGES_PCG_NODE_FILTER_BY_TAG, &s, {{a, b, c}}));
    }
    s.match = AGES_PCG_STRMATCH_EQUAL;
    s.operation = AGES_PCG_TAGFILTER_KEEP_TAGGED;
    s.tags = h.str("dry wet");
    s.tokenize_on_whitespace = 1;
    g.add("split on spaces", h, h.run(AGES_PCG_NODE_FILTER_BY_TAG, &s, {{a, b, c}}));
    g.check("filter_by_tag");
}

void branch()
{
    Golden g;
    Harness h;
    PointData* in = tagged(h, {}, 5);
    auto s = defaults<ages_pcg_branch_settings>(h, AGES_PCG_NODE_BRANCH);
    g.add("default", h, h.run(AGES_PCG_NODE_BRANCH, &s, {{in}}));
    s.output_to_b = 1;
    g.add("to B", h, h.run(AGES_PCG_NODE_BRANCH, &s, {{in}}));
    g.check("branch");
}

void switch_node()
{
    Golden g;
    Harness h;
    PointData* in = tagged(h, {}, 5);
    auto s = defaults<ages_pcg_switch_settings>(h, AGES_PCG_NODE_SWITCH);
    g.add("default, no options", h, h.run(AGES_PCG_NODE_SWITCH, &s, {{in}}));
    const int32_t numbers[] = {3, 0, 7};
    s.options_offset = h.put(numbers, sizeof numbers);
    s.option_count = 3;
    g.add("integer, second option", h, h.run(AGES_PCG_NODE_SWITCH, &s, {{in}}));
    s.integer_selection = 5;
    g.add("integer, no match", h, h.run(AGES_PCG_NODE_SWITCH, &s, {{in}}));
    const uint32_t words[] = {h.str("oak"), h.str("pine")};
    s.options_offset = h.put(words, sizeof words);
    s.option_count = 2;
    s.selection_mode = AGES_PCG_SWITCH_STRING;
    s.string_selection = h.str("pine");
    g.add("string", h, h.run(AGES_PCG_NODE_SWITCH, &s, {{in}}));
    s.string_selection = h.str("fir");
    g.add("string, no match", h, h.run(AGES_PCG_NODE_SWITCH, &s, {{in}}));
    s.string_selection = h.str("PINE");  // the original ignores case
    g.add("string, other case", h, h.run(AGES_PCG_NODE_SWITCH, &s, {{in}}));
    g.check("switch");
}

}  // namespace

int main()
{
    attribute_filter();
    attribute_filter_range();
    metadata_maths();
    create_attribute();
    add_tags();
    filter_by_tag();
    branch();
    switch_node();
    return 0;
}
