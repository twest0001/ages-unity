// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A graph of graph vertices and variables only, for the runtime tests.
#ifndef AGES_AG_TESTS_CONTROL_GRAPH_HPP
#define AGES_AG_TESTS_CONTROL_GRAPH_HPP

#include <string.h>

#include "tests/plugin_fixture.hpp"

namespace ages {
namespace ag {
namespace test {

// Inputs: Play, Go, Stop (triggers), Level (float). Outputs: Echo = Go, Started =
// Play, Done = Stop (finishes the instance), Value = Level through a delayed
// variable (watched).
inline std::vector<uint8_t> control_graph(float level_default)
{
    test::BlobBuilder b;
    const uint32_t play = b.add_input("Play", AGES_AG_TYPE_TRIGGER, AGES_AG_ROLE_PLAY);
    const uint32_t go = b.add_input("Go", AGES_AG_TYPE_TRIGGER);
    const uint32_t stop = b.add_input("Stop", AGES_AG_TYPE_TRIGGER);
    const uint32_t level =
        b.add_input("Level", AGES_AG_TYPE_FLOAT, AGES_AG_ROLE_NONE, b.lit_float(level_default));
    const uint32_t var = b.add_variable(AGES_AG_TYPE_FLOAT, b.lit_float(-1.0f));
    const uint32_t set = b.add_node("ages.var.set.float");
    const uint32_t get = b.add_node("ages.var.get_delayed.float");
    b.config(set, b.lit_int((int32_t)var));
    b.config(get, b.lit_int((int32_t)var));
    b.bind_input(set, "Value", level);
    b.output_from_input(b.add_output("Echo", AGES_AG_TYPE_TRIGGER), go);
    b.output_from_input(b.add_output("Started", AGES_AG_TYPE_TRIGGER), play);
    b.output_from_input(b.add_output("Done", AGES_AG_TYPE_TRIGGER, AGES_AG_ROLE_FINISHED), stop);
    b.output_from_node(b.add_output("Value", AGES_AG_TYPE_FLOAT, AGES_AG_ROLE_NONE, AGES_AG_VERTEX_WATCH), get,
                       "Value");
    return b.finish();
}
enum { kPlay, kGo, kStop, kLevel };
enum { kEcho, kStarted, kDone, kValue };

struct Seen {
    int32_t kind;
    uint32_t index;
    uint64_t frame, bits;
    bool operator==(const Seen& o) const
    {
        return kind == o.kind && index == o.index && frame == o.frame && bits == o.bits;
    }
};

inline ages_ag_command command(ages_ag_instance i, int32_t kind, uint32_t index, uint64_t at, uint64_t bits = 0,
                        int32_t type = AGES_AG_TYPE_NONE)
{
    ages_ag_command c = {};
    c.instance = i;
    c.kind = kind;
    c.index = index;
    c.at_frame = at;
    c.bits = bits;
    c.type = type;
    return c;
}

inline uint64_t float_bits(float v)
{
    uint32_t u;
    memcpy(&u, &v, 4);
    return u;
}

} // namespace test
} // namespace ag
} // namespace ages

#endif
