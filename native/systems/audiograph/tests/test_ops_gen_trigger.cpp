// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Trigger ops through OpHarness. The frame tables are worked out by hand.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "src/catalog.hpp"
#include "tests/op_harness.hpp"

using namespace ages::ag;
using ages::ag::test::OpHarness;

namespace {

constexpr int kBlock = 480;

typedef std::vector<int32_t> Frames;
typedef std::vector<uint64_t> Times;

void test_accumulate()
{
    OpHarness h("ages.trigger.accumulate.3");
    CHECK(h.create());
    h.trigger("In 0", 5);
    h.trigger("In 1", 10);
    h.run();
    CHECK(h.fired("Out").empty());
    h.trigger("In 2", 20);
    h.run();
    CHECK(h.fired("Out") == Frames{20});
    // Without Auto Reset it stays done until reset.
    h.trigger("In 0", 1);
    h.trigger("In 1", 2);
    h.trigger("In 2", 3);
    h.run();
    CHECK(h.fired("Out").empty());
    h.reset();
    // Inputs are taken in index order, so the completing input is In 1 here.
    h.trigger("In 2", 1);
    h.run();
    h.trigger("In 0", 50);
    h.trigger("In 1", 10);
    h.run();
    CHECK(h.fired("Out") == Frames{10});

    OpHarness again("ages.trigger.accumulate.2");
    again.set_bool("Auto Reset", true);
    CHECK(again.create());
    for (int block = 0; block < 3; ++block) {
        again.trigger("In 0", 7);
        again.run();
        CHECK(again.fired("Out").empty());
        again.trigger("In 1", 9);
        again.run();
        CHECK(again.fired("Out") == Frames{9});
    }
}

void test_any()
{
    OpHarness h("ages.trigger.any.3");
    CHECK(h.create());
    h.trigger("In 0", 30);
    h.trigger("In 0", 5);
    h.trigger("In 2", 10);
    h.trigger("In 1", 500); // the next block
    h.run();
    CHECK(h.fired("Out") == (Frames{5, 10, 30}));
    h.run();
    CHECK(h.fired("Out") == Frames{20});
}

std::vector<int> toss(OpHarness& h, int count)
{
    std::vector<int> sides;
    for (int i = 0; i < count; ++i) {
        h.trigger("Trigger", 3);
        h.run();
        CHECK(h.fired("Heads").size() + h.fired("Tails").size() == 1);
        sides.push_back(h.fired("Heads").empty() ? 0 : 1);
    }
    return sides;
}

void test_chance()
{
    for (const float probability : {0.0f, 1.0f}) {
        OpHarness h("ages.trigger.filter");
        h.set_float("Probability", probability);
        CHECK(h.create());
        for (int side : toss(h, 40)) CHECK(side == (int)probability);
    }
    OpHarness a("ages.trigger.filter"), b("ages.trigger.filter"), c("ages.trigger.filter");
    a.set_float("Probability", 0.5f);
    b.set_float("Probability", 0.5f);
    c.set_float("Probability", 0.5f);
    c.node_uid = 2;
    CHECK(a.create() && b.create() && c.create());
    const std::vector<int> sides = toss(a, 64);
    int heads = 0;
    for (int side : sides) heads += side;
    CHECK(heads > 12 && heads < 52);
    CHECK(toss(b, 64) == sides);
    CHECK(toss(c, 64) != sides);
    a.trigger("Reset", 0);
    CHECK(toss(a, 64) == sides);
    a.reset();
    CHECK(toss(a, 64) == sides);
}

void test_compare()
{
    // A = 3 against B = 5, then against 3, for each comparison type in turn.
    const bool less[6] = {false, true, true, false, true, false};
    const bool equal[6] = {true, false, false, false, true, true};
    for (int type = 0; type < 6; ++type) {
        OpHarness i("ages.trigger.compare.int32"), f("ages.trigger.compare.float");
        i.set_int("A", 3);
        i.set_int("B", 5);
        f.set_float("A", 3.0f);
        f.set_float("B", 5.0f);
        i.set_enum("Type", type);
        f.set_enum("Type", type);
        CHECK(i.create() && f.create());
        for (OpHarness* h : {&i, &f}) {
            h->trigger("Compare", 11);
            h->run();
            CHECK(h->fired("True") == (less[type] ? Frames{11} : Frames{}));
            CHECK(h->fired("False") == (less[type] ? Frames{} : Frames{11}));
        }
        i.set_int("B", 3);
        i.trigger("Compare", 12);
        i.run();
        CHECK(i.fired("True") == (equal[type] ? Frames{12} : Frames{}));
    }
    OpHarness b("ages.trigger.compare.bool");
    b.set_bool("A", true);
    b.set_bool("B", true);
    CHECK(b.create());
    b.trigger("Compare", 0);
    b.run();
    CHECK(b.fired("True") == Frames{0});
}

void test_gate_and_once()
{
    OpHarness gate("ages.trigger.gate");
    CHECK(gate.create());
    gate.trigger("Trigger In", 5);
    gate.run();
    CHECK(gate.fired("Trigger Out").empty());
    // Open, Close and Toggle apply to the whole block (5.9).
    gate.trigger("Trigger In", 5);
    gate.trigger("Open", 10);
    gate.run();
    CHECK(gate.fired("Trigger Out") == Frames{5});
    gate.trigger("Close", 0);
    gate.trigger("Trigger In", 5);
    gate.run();
    CHECK(gate.fired("Trigger Out").empty());
    gate.trigger("Toggle", 0);
    gate.trigger("Trigger In", 6);
    gate.run();
    CHECK(gate.fired("Trigger Out") == Frames{6});
    gate.reset();
    gate.trigger("Trigger In", 7);
    gate.run();
    CHECK(gate.fired("Trigger Out").empty());

    OpHarness once("ages.trigger.once");
    CHECK(once.create());
    once.trigger("Trigger In", 5);
    once.trigger("Trigger In", 10);
    once.run();
    CHECK(once.fired("Trigger Out") == Frames{5});
    // Triggers are taken before Reset, whatever their frames.
    once.trigger("Reset", 10);
    once.trigger("Trigger In", 20);
    once.run();
    CHECK(once.fired("Trigger Out").empty());
    once.trigger("Trigger In", 30);
    once.run();
    CHECK(once.fired("Trigger Out") == Frames{30});
}

void test_counter()
{
    OpHarness h("ages.trigger.counter");
    h.set_float("Start Value", 10.0f);
    h.set_float("Step Size", 2.0f);
    h.set_int("Reset Count", 3);
    CHECK(h.create());
    CHECK(h.float_out("Value") == 10.0f && h.int_out("Count") == 0);

    const int32_t counts[7] = {1, 2, 3, 1, 2, 3, 1};
    const float values[7] = {10, 12, 14, 10, 12, 14, 10};
    for (int i = 0; i < 7; ++i) {
        h.trigger("In", 10);
        h.run();
        CHECK(h.fired("On Trigger") == Frames{10});
        CHECK(h.int_out("Count") == counts[i] && h.float_out("Value") == values[i]);
        CHECK(h.fired("On Reset") == (i == 3 || i == 6 ? Frames{10} : Frames{}));
    }
    h.trigger("Reset", 100);
    h.run();
    CHECK(h.fired("On Reset") == Frames{100});
    CHECK(h.int_out("Count") == 0 && h.float_out("Value") == 10.0f);

    h.trigger("In", 0);
    h.run();
    h.reset();
    CHECK(h.int_out("Count") == 0 && h.float_out("Value") == 10.0f);
    h.run();
    CHECK(h.fired("On Trigger").empty() && h.fired("On Reset").empty());
}

void test_delay()
{
    OpHarness h("ages.trigger.delay");
    h.set_time("Delay Time", 1000.0 / 48000.0);
    CHECK(h.create());
    h.trigger("In", 100);
    CHECK(h.run_triggers("Out", 4) == Times{1100});
    // A new input moves the pending trigger: 1920 + 0, then 2400 + 10.
    h.trigger("In", 0);
    CHECK(h.run_triggers("Out", 1).empty());
    h.trigger("In", 10);
    CHECK(h.run_triggers("Out", 4) == Times{3410});
    // Reset removes what is pending.
    h.trigger("In", 0);
    CHECK(h.run_triggers("Out", 1).empty());
    h.trigger("Reset", 0);
    CHECK(h.run_triggers("Out", 4).empty());
    // So does a reset later in the same block.
    h.trigger("In", 5);
    h.trigger("Reset", 20);
    CHECK(h.run_triggers("Out", 4).empty());

    OpHarness now("ages.trigger.delay");
    now.set_time("Delay Time", 0.0);
    CHECK(now.create());
    now.trigger("In", 77);
    CHECK(now.run_triggers("Out", 2) == Times{77});
    now.set_time("Delay Time", -1.0);
    now.trigger("In", 3);
    CHECK(now.run_triggers("Out", 2) == Times{963});
}

void test_pipe()
{
    OpHarness h("ages.trigger.pipe");
    h.set_time("Delay Time", 1000.0 / 48000.0);
    CHECK(h.create());
    h.trigger("In", 0);
    h.trigger("In", 100);
    CHECK(h.run_triggers("Out", 1).empty());
    h.trigger("In", 20); // 500 + 1000
    CHECK(h.run_triggers("Out", 4) == (Times{1000, 1100, 1500}));

    h.trigger("In", 0);
    CHECK(h.run_triggers("Out", 1).empty());
    const std::vector<uint8_t> pending = h.save_state();
    const Times expected = h.run_triggers("Out", 3);
    CHECK(expected.size() == 1);
    h.load_state(pending);
    CHECK(h.run_triggers("Out", 3).size() == 1);
    h.trigger("In", 0);
    CHECK(h.run_triggers("Out", 1).empty());
    h.trigger("Reset", 0);
    CHECK(h.run_triggers("Out", 4).empty());

    OpHarness fresh("ages.trigger.pipe");
    CHECK(fresh.create());
    const std::vector<uint8_t> empty = fresh.save_state();
    fresh.trigger("In", 0);
    fresh.run();
    fresh.reset();
    CHECK(fresh.save_state() == empty);
    CHECK(fresh.run_triggers("Out", 200).empty());
}

void test_threshold()
{
    // Types: 0 rising, 1 falling, 2 absolute.
    const float signal[12] = {0, 0, 1, 1, 0, 1, 0, -1, -1, 0, 1, 0};
    const Frames expected[3] = {{2, 5, 10}, {4, 6, 11}, {2, 5, 7, 10}};
    for (int type = 0; type < 3; ++type) {
        OpHarness h("ages.trigger.on_threshold.audio");
        h.set_enum("Type", type);
        h.set_float("Threshold", type == 1 ? 0.5f : 0.85f);
        CHECK(h.create());
        for (int i = 0; i < kBlock; ++i) h.audio_in("In")[i] = i < 12 ? signal[i] : 0.0f;
        h.run();
        CHECK(h.fired("Out") == expected[type]);
    }

    OpHarness f("ages.trigger.on_threshold.float");
    CHECK(f.create());
    f.run();
    CHECK(f.fired("Out").empty());
    f.set_float("In", 1.0f);
    f.run();
    CHECK(f.fired("Out") == Frames{0});
    f.run();
    CHECK(f.fired("Out").empty());
    f.set_float("In", 0.0f);
    f.run();
    f.set_float("In", 0.9f);
    f.run();
    CHECK(f.fired("Out") == Frames{0});

    OpHarness i("ages.trigger.on_threshold.int32");
    i.set_int("In", 1);
    CHECK(i.create());
    i.run();
    CHECK(i.fired("Out").empty()); // 1 is not above 1
    i.set_int("In", 2);
    i.run();
    CHECK(i.fired("Out") == Frames{0});
}

void test_change()
{
    OpHarness h("ages.trigger.on_change.float");
    CHECK(h.create());
    h.run();
    CHECK(h.fired("Trigger").empty());
    h.set_float("Value", 2.0f);
    h.run();
    CHECK(h.fired("Trigger") == Frames{0});
    h.run();
    CHECK(h.fired("Trigger").empty());
    h.reset();
    h.run();
    CHECK(h.fired("Trigger").empty());

    OpHarness i("ages.trigger.on_change.int32"), b("ages.trigger.on_change.bool");
    CHECK(i.create() && b.create());
    i.set_int("Value", 7);
    b.set_bool("Value", false);
    i.run();
    b.run();
    CHECK(i.fired("Trigger") == Frames{0} && b.fired("Trigger") == Frames{0});
}

void test_route()
{
    OpHarness h("ages.trigger.route.float.3");
    h.set_float("Value 0", 1.5f);
    h.set_float("Value 1", 2.5f);
    h.set_float("Value 2", 3.5f);
    CHECK(h.create());
    CHECK(h.float_out("Value") == 1.5f);
    h.trigger("Set 2", 7);
    h.run();
    CHECK(h.fired("On Set") == Frames{7} && h.float_out("Value") == 3.5f);
    // The value follows the selected input with no trigger.
    h.set_float("Value 2", 4.5f);
    h.run();
    CHECK(h.fired("On Set").empty() && h.float_out("Value") == 4.5f);
    // The highest input wins, not the latest frame.
    h.trigger("Set 0", 30);
    h.trigger("Set 1", 20);
    h.run();
    CHECK(h.fired("On Set") == (Frames{20, 30}) && h.float_out("Value") == 2.5f);
    h.reset();
    CHECK(h.float_out("Value") == 1.5f);

    OpHarness a("ages.trigger.route.audio.2");
    CHECK(a.create());
    for (int i = 0; i < kBlock; ++i) {
        a.audio_in("Value 0")[i] = 0.25f;
        a.audio_in("Value 1")[i] = (float)i;
    }
    a.run();
    CHECK(a.audio_out("Value")[100] == 0.25f);
    a.trigger("Set 1", 0);
    a.run();
    CHECK(a.audio_out("Value")[100] == 100.0f);

    OpHarness t("ages.trigger.route.time.2"), n("ages.trigger.route.int32.8"), b("ages.trigger.route.bool.2");
    t.set_time("Value 1", 0.125);
    n.set_int("Value 7", -9);
    b.set_bool("Value 1", true);
    CHECK(t.create() && n.create() && b.create());
    t.trigger("Set 1", 0);
    n.trigger("Set 7", 0);
    b.trigger("Set 1", 0);
    t.run();
    n.run();
    b.run();
    CHECK(t.time_out("Value") == 0.125 && n.int_out("Value") == -9 && b.bool_out("Value"));
}

void test_select_sequence_toggle()
{
    OpHarness s("ages.trigger.select.4");
    CHECK(s.create());
    s.trigger("In", 5);
    s.run();
    CHECK(s.fired("Out 1") == Frames{5});
    CHECK(s.fired("Out 0").empty() && s.fired("Out 2").empty() && s.fired("Out 3").empty());
    for (const int32_t index : {-1, 4, 100}) {
        s.set_int("Index", index);
        s.trigger("In", 5);
        s.run();
        for (const char* out : {"Out 0", "Out 1", "Out 2", "Out 3"}) CHECK(s.fired(out).empty());
    }

    OpHarness q("ages.trigger.sequence.3");
    CHECK(q.create());
    for (int32_t f = 1; f <= 4; ++f) q.trigger("In", f);
    q.run();
    CHECK(q.fired("Out 0") == (Frames{1, 4}));
    CHECK(q.fired("Out 1") == Frames{2});
    CHECK(q.fired("Out 2") == Frames{3});
    q.trigger("Reset", 400);
    q.trigger("In", 8);
    q.run();
    CHECK(q.fired("Out 0") == Frames{8});
    q.reset();
    q.set_bool("Loop", false);
    for (int32_t f = 1; f <= 4; ++f) q.trigger("In", f);
    q.run();
    CHECK(q.fired("Out 0") == Frames{1} && q.fired("Out 1") == Frames{2} && q.fired("Out 2") == Frames{3});

    OpHarness t("ages.trigger.toggle");
    CHECK(t.create());
    CHECK(!t.bool_out("Value"));
    t.trigger("On", 5);
    t.run();
    CHECK(t.fired("Out") == Frames{5} && t.bool_out("Value"));
    // All On frames, then all Off frames.
    t.trigger("Off", 3);
    t.trigger("On", 10);
    t.run();
    CHECK(t.fired("Out") == (Frames{3, 10}) && !t.bool_out("Value"));
    t.set_bool("Init", true);
    t.reset();
    CHECK(t.bool_out("Value"));
}

void test_nan()
{
    OpHarness h("ages.debug.trigger_on_nan");
    CHECK(h.create());
    for (int i = 0; i < kBlock; ++i) h.audio_in("Audio In")[i] = 0.0f;
    h.audio_in("Audio In")[7] = NAN;
    h.audio_in("Audio In")[9] = INFINITY;
    h.run();
    CHECK(h.fired("Trigger Out") == (Frames{7, 9}));
    h.set_bool("Trigger Once", true);
    h.run();
    CHECK(h.fired("Trigger Out").empty());
    h.reset();
    h.run();
    CHECK(h.fired("Trigger Out") == Frames{7});
}

// Every registered arity exists and survives a block with every trigger firing.
void test_families()
{
    struct Family {
        const char* base;
        int first, last;
    };
    const Family families[] = {
        {"ages.trigger.accumulate", 1, 8}, {"ages.trigger.any", 2, 8},
        {"ages.trigger.select", 2, 8},     {"ages.trigger.sequence", 2, 8},
        {"ages.trigger.route.int32", 2, 8}, {"ages.trigger.route.float", 2, 8},
        {"ages.trigger.route.time", 2, 8},  {"ages.trigger.route.bool", 2, 8},
        {"ages.trigger.route.audio", 2, 8},
    };
    for (const Family& family : families) {
        for (int n = family.first; n <= family.last; ++n) {
            const std::string name = std::string(family.base) + "." + std::to_string(n);
            const OpDesc* op = catalog_find_name(name.c_str());
            CHECK(op != nullptr);
            if (!op) continue;
            OpHarness h(*op);
            CHECK(h.create());
            for (uint32_t i = 0; i < op->input_count; ++i)
                if (op->inputs[i].type == AGES_AG_TYPE_TRIGGER) h.trigger(op->inputs[i].name, (int32_t)i);
            h.run(2);
        }
    }
}

} // namespace

int main()
{
    TestHost host;
    CHECK(catalog_self_check(ages::Host(&host.api)));
    test_accumulate();
    test_any();
    test_chance();
    test_compare();
    test_gate_and_once();
    test_counter();
    test_delay();
    test_pipe();
    test_threshold();
    test_change();
    test_route();
    test_select_sequence_toggle();
    test_nan();
    test_families();
    printf("AGES-PASS ops gen trigger\n");
    return 0;
}
