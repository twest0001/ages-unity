// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// graph_register accepts good blobs and says why it rejects bad ones.
#include <string.h>

#include "epic/graph/variable_ops.hpp"
#include "src/catalog.hpp"
#include "tests/control_graph.hpp"
#include "tests/fx_graph.hpp"
#include "tests/m1_graphs.hpp"
#include "../../hosts/cli/scenarios_audiograph_graphs.h"

using namespace ages::ag;
using namespace ages::ag::test;

namespace {

void test_variable_ops_are_catalogued()
{
    CHECK(g_variable_op_count == 30);
    for (uint32_t i = 0; i < g_variable_op_count; ++i) {
        const OpDesc* op = g_variable_ops[i];
        bool found = false;
        for (uint32_t k = 0; k < catalog_count(); ++k) found = found || catalog_at(k) == op;
        CHECK(found);
        int32_t type = AGES_AG_TYPE_NONE;
        CHECK(variable_op_role(*op, &type) != kVarNone && type != AGES_AG_TYPE_NONE);
    }
}

void test_good_and_damaged()
{
    Plugin p;
    const std::vector<uint8_t> good = fx_graph();
    CHECK(p.register_graph(1, good) == AGES_OK);
    CHECK(p.register_graph(2, control_graph(1.0f)) == AGES_OK);
    CHECK(p.register_graph(0, good) == AGES_ERR_INVALID_ARG);
    CHECK(p.register_graph(3, good, 0x80) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->graph_unregister(p.ctx, 3) == AGES_ERR_NOT_FOUND);

    ages_ag_graph_info info = {};
    info.size = sizeof info;
    info.version = 1;
    CHECK(p.api->graph_info(p.ctx, 1, &info) == AGES_OK);
    CHECK(info.channels == 2 && info.node_count == 5 && info.input_count == 2);
    ages_ag_vertex_info vertex[2];
    uint32_t total = 0;
    CHECK(p.api->graph_vertices(p.ctx, 1, AGES_AG_SIDE_INPUT, 1, 2, vertex, &total) == AGES_OK && total == 2);
    float cutoff;
    memcpy(&cutoff, &vertex[0].default_bits, 4);
    CHECK(!strcmp(vertex[0].name, "Cutoff") && cutoff == 4000.0f);

    for (size_t cut = 0; cut < good.size(); cut += 37) {
        const std::vector<uint8_t> part(good.begin(), good.begin() + (long)cut);
        CHECK(p.register_graph(3, part.empty() ? std::vector<uint8_t>(1, 0) : part) == AGES_ERR_CORRUPT_DATA);
    }
    std::vector<uint8_t> bad = good;
    bad[0] ^= 1; // magic
    CHECK(p.register_graph(3, bad) == AGES_ERR_CORRUPT_DATA);
    bad = good;
    ages_ag_graph_header h;
    memcpy(&h, bad.data(), sizeof h);
    h.version += 1;
    memcpy(bad.data(), &h, sizeof h);
    CHECK(p.register_graph(3, bad) == AGES_ERR_VERSION);
    bad = good;
    bad[bad.size() - 1] ^= 1; // the hash no longer matches
    CHECK(p.register_graph(3, bad) == AGES_ERR_CORRUPT_DATA);
}

void expect(Plugin& p, const BlobBuilder& b, ages_result result)
{
    CHECK(p.register_graph(9, b.finish()) == result);
    if (result == AGES_OK) CHECK(p.api->graph_unregister(p.ctx, 9) == AGES_OK);
}

void test_graph_rules()
{
    Plugin p;
    const OpDesc& biquad = *catalog_find_name("ages.filter.biquad");
    {
        OpDesc unknown = biquad;
        unknown.name = "ages.filter.not_here";
        BlobBuilder b;
        b.add_node_desc(unknown);
        expect(p, b, AGES_ERR_VERSION);
    }
    {
        OpDesc newer = biquad;
        newer.op_version += 1;
        BlobBuilder b;
        b.add_node_desc(newer);
        expect(p, b, AGES_ERR_VERSION);
    }
    { // audio into a float
        BlobBuilder b;
        const uint32_t one = b.add_node("ages.filter.biquad"), two = b.add_node("ages.filter.biquad");
        b.edge(two, "Cutoff Frequency", one, "Out");
        expect(p, b, AGES_ERR_CORRUPT_DATA);
    }
    { // a cycle
        BlobBuilder b;
        const uint32_t one = b.add_node("ages.filter.biquad"), two = b.add_node("ages.filter.biquad");
        b.edge(two, "In", one, "Out");
        b.edge(one, "In", two, "Out");
        expect(p, b, AGES_ERR_CORRUPT_DATA);
    }
    for (const char* read : {"ages.var.get_delayed.audio", "ages.var.get.audio"}) {
        // A loop through a variable is only legal through the delayed read.
        BlobBuilder b;
        const uint32_t var = b.add_variable(AGES_AG_TYPE_AUDIO);
        const uint32_t get = b.add_node(read);
        const uint32_t filter = b.add_node("ages.filter.biquad");
        const uint32_t set = b.add_node("ages.var.set.audio");
        b.config(get, b.lit_int((int32_t)var));
        b.config(set, b.lit_int((int32_t)var));
        b.edge(filter, "In", get, "Value");
        b.edge(set, "Value", filter, "Out");
        expect(p, b, strstr(read, "delayed") ? AGES_OK : AGES_ERR_CORRUPT_DATA);
    }
    { // two setters
        BlobBuilder b;
        const uint32_t var = b.add_variable(AGES_AG_TYPE_FLOAT, b.lit_float(0.0f));
        for (int k = 0; k < 2; ++k) b.config(b.add_node("ages.var.set.float"), b.lit_int((int32_t)var));
        expect(p, b, AGES_ERR_CORRUPT_DATA);
    }
    { // a variable that is not there
        BlobBuilder b;
        b.config(b.add_node("ages.var.get.float"), b.lit_int(3));
        expect(p, b, AGES_ERR_CORRUPT_DATA);
    }
    { // two outputs with one role
        BlobBuilder b;
        const uint32_t node = b.add_node("ages.filter.biquad");
        for (const char* name : {"A", "B"})
            b.output_from_node(b.add_output(name, AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0), node, "Out");
        b.layout(AGES_AG_LAYOUT_STEREO);
        expect(p, b, AGES_ERR_CORRUPT_DATA);
    }
    { // two nodes with one uid
        BlobBuilder b;
        const uint32_t one = b.add_node("ages.filter.biquad"), two = b.add_node("ages.filter.biquad");
        b.set_uid(one, 5);
        b.set_uid(two, 5);
        expect(p, b, AGES_ERR_CORRUPT_DATA);
    }
}

// The bytes the command-line host registers are the M1 graphs.
void test_scenario_graphs()
{
    CHECK(synth_pad_graph() ==
          std::vector<uint8_t>(k_synth_pad_graph, k_synth_pad_graph + sizeof k_synth_pad_graph));
    CHECK(footsteps_graph() ==
          std::vector<uint8_t>(k_footsteps_graph, k_footsteps_graph + sizeof k_footsteps_graph));
    CHECK(drone_graph() == std::vector<uint8_t>(k_drone_graph, k_drone_graph + sizeof k_drone_graph));
}

} // namespace

int main()
{
    test_scenario_graphs();
    test_variable_ops_are_catalogued();
    test_good_and_damaged();
    test_graph_rules();
    return 0;
}
