// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A graph of effect ops for the runtime tests: a delay whose output is filtered and
// fed back through a variable, into a stereo plate reverb. "Reset" resets the delay,
// "Cutoff" drives the filter.
#ifndef AGES_AG_TESTS_FX_GRAPH_HPP
#define AGES_AG_TESTS_FX_GRAPH_HPP

#include "tests/plugin_fixture.hpp"

namespace ages {
namespace ag {
namespace test {

enum { kFxReset, kFxCutoff };

inline std::vector<uint8_t> fx_graph(float cutoff = 4000.0f, bool reverb = true)
{
    BlobBuilder b;
    const uint32_t reset = b.add_input("Reset", AGES_AG_TYPE_TRIGGER);
    const uint32_t hz = b.add_input("Cutoff", AGES_AG_TYPE_FLOAT, AGES_AG_ROLE_NONE, b.lit_float(cutoff));
    const uint32_t var = b.add_variable(AGES_AG_TYPE_AUDIO);
    const uint32_t get = b.add_node("ages.var.get_delayed.audio");
    const uint32_t delay = b.add_node("ages.delay.delay");
    const uint32_t filter = b.add_node("ages.filter.biquad");
    const uint32_t set = b.add_node("ages.var.set.audio");
    b.config(get, b.lit_int((int32_t)var));
    b.config(set, b.lit_int((int32_t)var));
    b.edge(delay, "In", get, "Value");
    b.set_time(delay, "Delay Time", 0.013);
    b.set_time(delay, "Max Delay Time", 0.1);
    b.set_float(delay, "Dry Level", 0.5f);
    b.set_float(delay, "Feedback", 0.4f);
    b.bind_input(delay, "Reset", reset);
    b.edge(filter, "In", delay, "Out");
    b.bind_input(filter, "Cutoff Frequency", hz);
    b.edge(set, "Value", filter, "Out");
    uint32_t left = filter, right = delay;
    const char *out_left = "Out", *out_right = "Out";
    if (reverb) {
        const uint32_t plate = b.add_node("ages.reverb.plate");
        b.edge(plate, "In Left", filter, "Out");
        b.edge(plate, "In Right", delay, "Out");
        left = right = plate;
        out_left = "Out Left";
        out_right = "Out Right";
    }
    b.output_from_node(b.add_output("Out Left", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0), left, out_left);
    b.output_from_node(b.add_output("Out Right", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0 + 1), right, out_right);
    b.layout(AGES_AG_LAYOUT_STEREO);
    return b.finish();
}

} // namespace test
} // namespace ag
} // namespace ages

#endif
