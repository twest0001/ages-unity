// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Writes probe.agraph with the native test builder: the same graph as
// probe.json, in the compiler's order, so the C# compiler can be compared with it
// byte for byte. Run scripts: see make_probe.sh next to this file.
#include "tests/blob_builder.hpp"

using ages::ag::test::BlobBuilder;

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    BlobBuilder b;
    const int F = AGES_AG_TYPE_FLOAT;

    b.add_input("Cutoff", F, AGES_AG_ROLE_NONE, b.lit_float(800.0f));
    b.add_input("Play", AGES_AG_TYPE_TRIGGER, AGES_AG_ROLE_PLAY);
    b.add_input("Mode", AGES_AG_TYPE_ENUM, AGES_AG_ROLE_NONE, b.lit_enum(1), 0, 0,
                ages_name_id("ages.enum.biquad_filter_type"));
    b.add_input("Times", F | AGES_AG_TYPE_ARRAY, AGES_AG_ROLE_NONE,
                b.lit_array<float>(F, {1.0f, 2.0f, 3.5f}), 0, 8);
    b.add_input("Count", AGES_AG_TYPE_INT32, AGES_AG_ROLE_NONE, b.lit_int(-3));
    b.add_input("Dur", AGES_AG_TYPE_TIME, AGES_AG_ROLE_NONE, b.lit_time(0.5));
    b.add_input("Sample", AGES_AG_TYPE_BUFFER, AGES_AG_ROLE_NONE, b.lit_buffer(7));
    b.add_input("Label", AGES_AG_TYPE_STRING, AGES_AG_ROLE_NONE, b.lit_string("hello"),
                AGES_AG_VERTEX_CONSTRUCTOR);
    b.add_input("Off", AGES_AG_TYPE_BOOL, AGES_AG_ROLE_NONE, b.lit_bool(true), AGES_AG_VERTEX_PRIVATE);
    b.add_input("Azimuth", F, AGES_AG_ROLE_AZIMUTH);

    const uint32_t get_fb = b.add_node("ages.var.get.float");
    b.config(get_fb, b.lit_int(0));

    const uint32_t filter = b.add_node("ages.filter.biquad", "Filter");
    b.set_uid(filter, 42);
    b.bind_input(filter, "Cutoff Frequency", 0);
    b.set_float(filter, "Gain", -6.0f);
    b.bind_input(filter, "Type", 2);

    const uint32_t echo = b.add_node("ages.delay.delay", "Echo");
    b.edge(echo, "In", filter, "Out");
    b.set_time(echo, "Delay Time", 0.25);
    b.edge(echo, "Feedback", get_fb, "Value");
    b.set_time(echo, "Max Delay Time", 2.0);
    b.bind_input(echo, "Reset", 1);

    const uint32_t plate = b.add_node("ages.reverb.plate");
    b.set_bool(plate, "Bypass", false);
    b.edge(plate, "In Left", echo, "Out");
    b.edge(plate, "In Right", echo, "Out");
    b.set_float(plate, "Wet Level", 0.5f);

    const uint32_t set_level = b.add_node("ages.var.set.float");
    b.config(set_level, b.lit_int(1));
    b.bind_input(set_level, "Value", 0);

    const uint32_t get_level = b.add_node("ages.var.get.float");
    b.config(get_level, b.lit_int(1));

    b.add_variable(F, b.lit_float(0.25f));
    b.add_variable(F);

    uint32_t o = b.add_output("Left", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0);
    b.output_from_node(o, plate, "Out Left");
    o = b.add_output("Right", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0 + 1);
    b.output_from_node(o, plate, "Out Right");
    o = b.add_output("Done", AGES_AG_TYPE_TRIGGER, AGES_AG_ROLE_FINISHED);
    b.output_from_input(o, 1);
    o = b.add_output("Level", F, AGES_AG_ROLE_NONE, AGES_AG_VERTEX_WATCH);
    b.output_from_node(o, get_level, "Value");
    o = b.add_output("Const", F);
    b.output_from_literal(o, b.lit_float(2.5f));
    o = b.add_output("Same", F);
    b.output_from_input(o, 0);

    b.order(filter, echo);        // from the document
    b.order(set_level, get_level); // the variable's write before its read
    b.layout(AGES_AG_LAYOUT_STEREO);

    const std::vector<uint8_t> blob = b.finish();
    FILE* f = fopen(argv[1], "wb");
    if (!f) return 1;
    fwrite(blob.data(), 1, blob.size(), f);
    return fclose(f) ? 1 : 0;
}
