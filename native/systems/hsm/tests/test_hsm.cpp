// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tests for the hsm library, through its function table only.
//   AGES_UPDATE_GOLDEN=1 rewrites tests/golden_trace.txt.

#include <stdlib.h>

#include <map>
#include <string>
#include <thread>

#include "ages/ages_hsm.h"
#include "asset_builder.hpp"
#include "../../sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

using test::Bytes;

namespace {

const ages_plugin_desc* g_desc;
const ages_hsm_api* g_api;

struct Ctx {
    ages_plugin_ctx* ctx = nullptr;
    // What a host remembers: the activation of each task it was last told to
    // enter, by (instance, task index).
    std::map<std::pair<uint64_t, uint32_t>, uint32_t> activations;
    Ctx() { CHECK(g_desc->init(test::host(), &ctx) == AGES_OK); }
    ~Ctx() { g_desc->shutdown(ctx); }
    ages_result add_asset(uint64_t id, const Bytes& blob)
    {
        const ages_cview v = { blob.data(), blob.size(), 1, 0 };
        return g_api->asset_register(ctx, id, v);
    }
    ages_hsm_instance create(uint64_t asset, uint64_t user = 0)
    {
        ages_hsm_instance h = { 0 };
        CHECK(g_api->instance_create(ctx, asset, user, &h) == AGES_OK);
        return h;
    }
    std::vector<ages_hsm_cmd> tick(float dt, uint32_t begin, uint32_t end)
    {
        std::vector<ages_hsm_cmd> cmds(size_t(end - begin) * AGES_HSM_MAX_CMDS_PER_TICK);
        uint32_t n = 0;
        const ages_view v = { cmds.data(), cmds.size(), sizeof(ages_hsm_cmd), 0 };
        CHECK(g_api->tick_range(ctx, dt, begin, end, &v, &n) == AGES_OK);
        cmds.resize(n);
        return cmds;
    }
    // The range form does not record (tests call it from several threads).
    std::vector<ages_hsm_cmd> tick(float dt)
    {
        std::vector<ages_hsm_cmd> cmds = tick(dt, 0, count());
        note(cmds);
        return cmds;
    }
    void note(const std::vector<ages_hsm_cmd>& cmds)
    {
        for (const ages_hsm_cmd& c : cmds)
            if (c.kind == AGES_HSM_CMD_TASK_ENTER) activations[{ c.inst.id, c.task_index }] = c.activation;
    }
    uint32_t activation(ages_hsm_instance i, uint32_t task) const
    {
        const auto it = activations.find({ i.id, task });
        return it == activations.end() ? 0u : it->second;
    }
    uint32_t count()
    {
        uint32_t n = 0;
        CHECK(g_api->instance_count(ctx, &n) == AGES_OK);
        return n;
    }
    ages_result post(ages_hsm_instance i, const char* event, uint64_t payload = 0)
    {
        const ages_hsm_event_in e = { i, ages_name_id(event), 0, payload };
        return g_api->events_post(ctx, &e, 1);
    }
    ages_result result(ages_hsm_instance i, uint32_t task, int32_t status)
    {
        return result(i, task, status, activation(i, task));
    }
    ages_result result(ages_hsm_instance i, uint32_t task, int32_t status, uint32_t activation)
    {
        const ages_hsm_task_result r = { i, task, status, activation, 0 };
        return g_api->task_results(ctx, &r, 1);
    }
    ages_result param(ages_hsm_instance i, uint32_t index, uint32_t bits)
    {
        const ages_hsm_param_write w = { i, index, bits };
        return g_api->params_write(ctx, &w, 1);
    }
    ages_hsm_instance_info info(ages_hsm_instance i)
    {
        ages_hsm_instance_info out = {};
        out.size = sizeof(out);
        CHECK(g_api->instance_info(ctx, i, &out) == AGES_OK);
        return out;
    }
};

// ---- golden trace ------------------------------------------------------------

std::string run_golden()
{
    using namespace village;
    Ctx c;
    CHECK(c.add_asset(1, asset()) == AGES_OK);
    const ages_hsm_instance a = c.create(1, 100);
    std::string trace;
    char line[160];
    auto step = [&](int t, const char* note) {
        snprintf(line, sizeof(line), "-- tick %d%s%s\n", t, *note ? ": " : "", note);
        trace += line;
        for (const ages_hsm_cmd& cmd : c.tick(0.25f)) {
            static const char* kinds[] = { "?", "enter", "exit", "  task+", "  task-" };
            if (cmd.task_index == AGES_HSM_NONE)
                snprintf(line, sizeof(line), "%s %s\n", kinds[cmd.kind], kStateNames[cmd.state]);
            else
                snprintf(line, sizeof(line), "%s %s (%s, params %u+%u)\n", kinds[cmd.kind], kTaskNames[cmd.task_index],
                         kStateNames[cmd.state], cmd.param_offset, cmd.param_count);
            trace += line;
        }
        const ages_hsm_instance_info i = c.info(a);
        trace += "   path:";
        for (uint32_t k = 0; k < i.path_len; ++k)
            trace += std::string(k ? "/" : " ") + kStateNames[i.path[k]];
        snprintf(line, sizeof(line), " status %d\n", i.status);
        trace += line;
    };
    int t = 0;
    step(++t, "start");
    step(++t, "");
    step(++t, "");
    step(++t, "");
    step(++t, "idle times out at 1 s");
    CHECK(c.result(a, kTaskFind, AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
    step(++t, "bench found");
    CHECK(c.result(a, kTaskWait, AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
    step(++t, "stale result is ignored");
    CHECK(c.result(a, kTaskWalk, AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
    step(++t, "arrived");
    CHECK(c.result(a, kTaskUse, AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
    step(++t, "done sitting");
    CHECK(c.post(a, "wake", 7) == AGES_OK);
    step(++t, "wake event");
    CHECK(c.info(a).last_event_id == ages_name_id("wake"));
    CHECK(c.info(a).last_event_payload == 7);
    CHECK(c.result(a, kTaskFind, AGES_HSM_TASK_FAILED) == AGES_OK);
    step(++t, "no bench: work fails back to idle");
    CHECK(c.param(a, kParamNear, 1) == AGES_OK);
    CHECK(c.post(a, "wake") == AGES_OK);
    step(++t, "wake again");
    CHECK(c.result(a, kTaskFind, AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
    step(++t, "already near: walk is skipped");
    CHECK(c.post(a, "alarm") == AGES_OK);
    step(++t, "alarm");
    step(++t, "");
    step(++t, "flee times out at 0.5 s");
    float danger = 1.0f;
    uint32_t bits;
    memcpy(&bits, &danger, 4);
    CHECK(c.param(a, kParamDanger, bits) == AGES_OK);
    step(++t, "danger: condition transition on the root");
    CHECK(c.param(a, kParamDanger, 0) == AGES_OK);
    CHECK(c.post(a, "quit") == AGES_OK);
    step(++t, "quit: the machine succeeds");
    step(++t, "stopped machines stay stopped");
    CHECK(c.info(a).status == AGES_HSM_STATUS_SUCCEEDED);
    return trace;
}

void test_golden()
{
    const std::string path = std::string(AGES_TEST_DATA_DIR) + "/golden_trace.txt";
    const std::string trace = run_golden();
    if (getenv("AGES_UPDATE_GOLDEN")) {
        FILE* f = fopen(path.c_str(), "wb");
        CHECK(f != nullptr);
        if (f) {
            fwrite(trace.data(), 1, trace.size(), f);
            fclose(f);
        }
        return;
    }
    std::string golden;
    if (FILE* f = fopen(path.c_str(), "rb")) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
            golden.append(buf, n);
        fclose(f);
    }
    CHECK(golden == trace);
    if (golden != trace) printf("%s", trace.c_str());
}

// ---- random village runs -----------------------------------------------------

// Drive every instance with random inputs that depend only on (seed, tick,
// instance), so a run can be split, saved and replayed.
void feed(Ctx& c, const std::vector<ages_hsm_instance>& all, uint32_t tick, uint64_t seed)
{
    using namespace village;
    for (size_t i = 0; i < all.size(); ++i) {
        test::Random r(seed ^ (uint64_t(tick) << 32) ^ i);
        const uint32_t what = r.below(16);
        if (what < 5) c.result(all[i], 1 + r.below(4), r.below(8) ? AGES_HSM_TASK_SUCCEEDED : AGES_HSM_TASK_FAILED);
        else if (what == 5) c.post(all[i], "wake", r.u64());
        else if (what == 6) c.post(all[i], "alarm", r.u64());
        else if (what == 7) c.param(all[i], kParamNear, r.below(2));
        else if (what == 8) {
            const float d = r.below(4) == 0 ? 1.0f : 0.0f;
            uint32_t bits;
            memcpy(&bits, &d, 4);
            c.param(all[i], kParamDanger, bits);
        } else if (what == 9 && r.below(50) == 0) c.post(all[i], "quit");
    }
}

std::vector<ages_hsm_instance> spawn(Ctx& c, uint32_t n)
{
    CHECK(c.add_asset(1, village::asset()) == AGES_OK);
    CHECK(c.add_asset(2, village::asset(true)) == AGES_OK);
    std::vector<ages_hsm_instance> all;
    for (uint32_t i = 0; i < n; ++i)
        all.push_back(c.create(1 + i % 2, i));
    return all;
}

void append(Bytes& out, const std::vector<ages_hsm_cmd>& cmds)
{
    const uint8_t* p = reinterpret_cast<const uint8_t*>(cmds.data());
    out.insert(out.end(), p, p + cmds.size() * sizeof(ages_hsm_cmd));
}

void test_parallel()
{
    const uint32_t n = 10000, ticks = 40;
    Ctx one, many;
    const auto a = spawn(one, n), b = spawn(many, n);
    Bytes out_one, out_many;
    for (uint32_t t = 0; t < ticks; ++t) {
        feed(one, a, t, 11);
        feed(many, b, t, 11);
        const auto whole = one.tick(0.1f, 0, n);
        one.note(whole);
        append(out_one, whole);
        std::vector<std::vector<ages_hsm_cmd>> parts(8);
        std::vector<std::thread> threads;
        for (uint32_t k = 0; k < 8; ++k)
            threads.emplace_back([&, k] { parts[k] = many.tick(0.1f, n * k / 8, n * (k + 1) / 8); });
        for (auto& th : threads)
            th.join();
        for (const auto& p : parts) {
            many.note(p);
            append(out_many, p);
        }
    }
    CHECK(out_one.size() > n * sizeof(ages_hsm_cmd));
    CHECK(out_one == out_many);
    CHECK(test::save_state(g_desc, one.ctx) == test::save_state(g_desc, many.ctx));
}

void test_state()
{
    const uint32_t n = 200;
    Bytes full, split, half;
    Bytes blob_full, blob_split;
    {
        Ctx c;
        const auto all = spawn(c, n);
        for (uint32_t t = 0; t < 1000; ++t) {
            feed(c, all, t, 5);
            const auto cmds = c.tick(0.1f);
            if (t >= 500) append(full, cmds);
        }
        blob_full = test::save_state(g_desc, c.ctx);
    }
    {
        Ctx first;
        const auto all = spawn(first, n);
        for (uint32_t t = 0; t < 500; ++t) {
            feed(first, all, t, 5);
            first.tick(0.1f);
        }
        feed(first, all, 500, 5); // queued inputs go through the blob too
        half = test::save_state(g_desc, first.ctx);

        Ctx second;
        CHECK(second.add_asset(1, village::asset()) == AGES_OK);
        CHECK(second.add_asset(2, village::asset(true)) == AGES_OK);
        CHECK(g_desc->state_load(second.ctx, half.data(), half.size()) == AGES_OK);
        CHECK(test::save_state(g_desc, second.ctx) == half);
        second.activations = first.activations;  // the host's side of the save
        for (uint32_t t = 500; t < 1000; ++t) {
            if (t > 500) feed(second, all, t, 5);
            append(split, second.tick(0.1f));
        }
        blob_split = test::save_state(g_desc, second.ctx);
        CHECK(g_desc->state_load(second.ctx, half.data(), half.size()) == AGES_ERR_STATE);
    }
    CHECK(!full.empty());
    CHECK(full == split);
    CHECK(blob_full == blob_split);

    // Unknown chunks.
    {
        Ctx c;
        CHECK(c.add_asset(1, village::asset()) == AGES_OK);
        CHECK(c.add_asset(2, village::asset(true)) == AGES_OK);
        const Bytes required = test::add_chunk(half, AGES_CHUNK_REQUIRED);
        test::g_quiet = true;
        CHECK(g_desc->state_load(c.ctx, required.data(), required.size()) == AGES_ERR_CORRUPT_DATA);
        test::g_quiet = false;
        CHECK(c.count() == 0);
        const Bytes optional = test::add_chunk(half, 0);
        CHECK(g_desc->state_load(c.ctx, optional.data(), optional.size()) == AGES_OK);
        CHECK(c.count() == n);
        CHECK(test::save_state(g_desc, c.ctx) == half);
    }
    // A missing asset fails; a changed one restarts its instances.
    {
        test::g_quiet = true;
        Ctx missing;
        CHECK(missing.add_asset(1, village::asset()) == AGES_OK);
        CHECK(g_desc->state_load(missing.ctx, half.data(), half.size()) == AGES_ERR_NOT_FOUND);
        CHECK(missing.count() == 0);
        Ctx changed;
        CHECK(changed.add_asset(1, village::asset()) == AGES_OK);
        CHECK(changed.add_asset(2, village::asset()) == AGES_OK);
        CHECK(g_desc->state_load(changed.ctx, half.data(), half.size()) == AGES_OK);
        CHECK(changed.count() == n);
        changed.tick(0.1f);
        test::g_quiet = false;
    }
}

void test_behaviour()
{
    using namespace village;
    Ctx c;
    CHECK(c.add_asset(1, asset()) == AGES_OK);
    CHECK(c.add_asset(1, asset()) == AGES_OK); // identical: no restart
    const ages_hsm_instance a = c.create(1);
    CHECK(c.info(a).path_len == 0);
    CHECK(c.tick(0.1f).size() == 3);
    CHECK(c.info(a).path_len == 2);
    CHECK(c.tick(0.1f).empty());
    CHECK(c.info(a).time_in_state > 0.09f);

    // Queue limit.
    for (uint32_t i = 0; i < AGES_HSM_MAX_EVENTS; ++i)
        CHECK(c.post(a, "nothing") == AGES_OK);
    CHECK(c.post(a, "nothing") == AGES_ERR_BUFFER_TOO_SMALL);
    c.tick(0.1f);
    CHECK(c.post(a, "nothing") == AGES_OK);

    uint32_t params[4] = {};
    CHECK(g_api->params_read(c.ctx, a, 0, 3, params) == AGES_OK);
    CHECK(g_api->params_read(c.ctx, a, 2, 3, params) == AGES_ERR_INVALID_ARG);
    CHECK(c.param(a, 99, 1) == AGES_ERR_INVALID_ARG);
    CHECK(c.result(a, 1, 7) == AGES_ERR_INVALID_ARG);
    CHECK(g_api->asset_unregister(c.ctx, 1) == AGES_ERR_STATE);
    CHECK(g_api->asset_unregister(c.ctx, 9) == AGES_ERR_NOT_FOUND);

    // Replacing the asset restarts live instances.
    test::g_quiet = true;
    CHECK(c.add_asset(1, asset(true)) == AGES_OK);
    test::g_quiet = false;
    CHECK(c.info(a).path_len == 0);
    CHECK(c.tick(0.1f).size() == 3);

    // Stale and null handles.
    CHECK(g_api->instance_destroy(c.ctx, a) == AGES_OK);
    CHECK(g_api->instance_destroy(c.ctx, a) == AGES_ERR_INVALID_HANDLE);
    const ages_hsm_instance b = c.create(1);
    CHECK(b.id != a.id);
    CHECK(c.post(a, "wake") == AGES_ERR_INVALID_HANDLE);
    CHECK(c.result(a, 1, 1) == AGES_ERR_INVALID_HANDLE);
    CHECK(c.param(a, 0, 1) == AGES_ERR_INVALID_HANDLE);
    CHECK(g_api->params_read(c.ctx, a, 0, 1, params) == AGES_ERR_INVALID_HANDLE);
    ages_hsm_instance_info info = {};
    info.size = sizeof(info);
    CHECK(g_api->instance_info(c.ctx, a, &info) == AGES_ERR_INVALID_HANDLE);
    const ages_hsm_instance null_handle = { 0 };
    CHECK(g_api->instance_info(c.ctx, null_handle, &info) == AGES_ERR_INVALID_HANDLE);

    // Output view too small.
    ages_hsm_cmd few[4];
    const ages_view v = { few, 4, sizeof(ages_hsm_cmd), 0 };
    uint32_t n = 1;
    CHECK(g_api->tick_range(c.ctx, 0.1f, 0, 1, &v, &n) == AGES_ERR_INVALID_ARG);
    CHECK(g_api->tick_range(c.ctx, 0.1f, 0, 2, &v, &n) == AGES_ERR_INVALID_ARG);
}

// Pass-through states (no tasks) chain, bounded per tick; random order uses the
// saved PRNG; COMPLETE_ALL waits for every task.
void test_rules()
{
    using assets::Builder;
    {
        Builder b; // root{A -> B -> A ...}, nothing has a task
        const uint32_t root = b.state("root", AGES_HSM_NONE);
        const uint32_t a = b.state("a", root), bb = b.state("b", root);
        b.on(a, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, bb);
        b.on(bb, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, a);
        Ctx c;
        CHECK(c.add_asset(1, b.build()) == AGES_OK);
        c.create(1);
        CHECK(c.tick(0.1f).size() == 2);
        CHECK(c.tick(0.1f).size() == 2 * AGES_HSM_MAX_TRANSITIONS_PER_TICK);
    }
    {
        Builder b; // unhandled completion restarts from the root, once per tick
        const uint32_t root = b.state("root", AGES_HSM_NONE);
        b.state("only", root);
        Ctx c;
        CHECK(c.add_asset(1, b.build()) == AGES_OK);
        c.create(1);
        CHECK(c.tick(0.1f).size() == 2);
        CHECK(c.tick(0.1f).size() == 4);
    }
    {
        Builder b;
        const uint32_t root = b.state("root", AGES_HSM_NONE, AGES_HSM_STATE_RANDOM_CHILDREN);
        for (int i = 0; i < 4; ++i) {
            const uint32_t s = b.state("pick", root);
            b.task(s, 1);
        }
        Ctx c;
        CHECK(c.add_asset(1, b.build()) == AGES_OK);
        for (int i = 0; i < 400; ++i)
            c.create(1);
        int seen[5] = {};
        for (const ages_hsm_cmd& cmd : c.tick(0.1f))
            if (cmd.kind == AGES_HSM_CMD_STATE_ENTER) ++seen[cmd.state];
        CHECK(seen[0] == 400);
        for (int i = 1; i <= 4; ++i)
            CHECK(seen[i] > 50);
    }
    {
        Builder b;
        const uint32_t root = b.state("root", AGES_HSM_NONE);
        const uint32_t a = b.state("a", root, AGES_HSM_STATE_COMPLETE_ALL), done = b.state("done", root);
        const uint32_t t0 = b.task(a, 1), t1 = b.task(a, 2);
        b.task(done, 3);
        b.on(a, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, done);
        Ctx c;
        CHECK(c.add_asset(1, b.build()) == AGES_OK);
        const ages_hsm_instance i = c.create(1);
        c.tick(0.1f);
        CHECK(c.result(i, t0, AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
        CHECK(c.tick(0.1f).empty());
        CHECK(c.result(i, t1, AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
        CHECK(c.tick(0.1f).size() == 5); // two task exits, exit, enter, task
    }
    {
        // Priority: the leaf wins ties, a higher priority on an ancestor wins.
        Builder b;
        const uint32_t root = b.state("root", AGES_HSM_NONE);
        const uint32_t a = b.state("a", root), low = b.state("low", root), high = b.state("high", root);
        b.task(a, 1);
        b.task(low, 1);
        b.task(high, 1);
        b.on(a, AGES_HSM_TRIGGER_EVENT, low, 0, "tie");
        b.on(root, AGES_HSM_TRIGGER_EVENT, high, 0, "tie");
        b.on(a, AGES_HSM_TRIGGER_EVENT, low, 0, "over");
        b.on(root, AGES_HSM_TRIGGER_EVENT, high, 1, "over");
        Ctx c;
        CHECK(c.add_asset(1, b.build()) == AGES_OK);
        const ages_hsm_instance x = c.create(1), y = c.create(1);
        c.tick(0.1f);
        // UE consumes the event when a transition is selected, so a second
        // transition on the same event needs a second event.
        CHECK(c.post(x, "tie") == AGES_OK);
        CHECK(c.post(y, "over") == AGES_OK);
        CHECK(c.post(y, "over") == AGES_OK);
        c.tick(0.1f);
        CHECK(c.info(x).path[1] == low);
        CHECK(c.info(y).path[1] == high);
    }
}

// A result belongs to one activation of a task: once its state is left, even if
// entered again at once, the old result must not count.
void test_activations()
{
    using assets::Builder;
    auto asset = [](uint32_t kind) {
        Builder b;  // root(task) { a(task), b(task) }
        const uint32_t root = b.state("root", AGES_HSM_NONE);
        const uint32_t a = b.state("a", root), bb = b.state("b", root);
        b.task(root, 1);
        b.task(a, 2);
        b.task(bb, kind);
        b.on(root, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, bb);
        b.on(a, AGES_HSM_TRIGGER_EVENT, a, 0, "again");
        b.on(a, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, bb);
        return b.build();
    };
    constexpr uint32_t kRootTask = 0, kA = 1, kB = 2;
    constexpr int32_t ok = AGES_HSM_TASK_SUCCEEDED, bad = AGES_HSM_TASK_FAILED;
    {
        Ctx c;
        CHECK(c.add_asset(1, asset(3)) == AGES_OK);
        const ages_hsm_instance i = c.create(1);
        auto cmds = c.tick(0.1f);
        const uint32_t first = c.activation(i, kA), root = c.activation(i, kRootTask);
        CHECK(first != 0 && root != 0 && first != root);
        for (const ages_hsm_cmd& cmd : cmds)
            CHECK((cmd.kind == AGES_HSM_CMD_TASK_ENTER) == (cmd.activation != 0));

        CHECK(c.post(i, "again") == AGES_OK);
        cmds = c.tick(0.1f);  // a is left and entered again
        CHECK(cmds.size() == 4);
        CHECK(cmds[0].kind == AGES_HSM_CMD_TASK_EXIT && cmds[0].activation == first);
        const uint32_t second = c.activation(i, kA);
        CHECK(second != 0 && second != first && second != root);

        // The late results of the first activation, and made-up numbers.
        CHECK(c.result(i, kA, ok, first) == AGES_OK);
        CHECK(c.result(i, kA, bad, first) == AGES_OK);
        CHECK(c.result(i, kA, ok, 0) == AGES_OK);
        CHECK(c.result(i, kA, ok, second + 1) == AGES_OK);
        CHECK(c.result(i, kA, ok, root) == AGES_OK);
        CHECK(c.tick(0.1f).empty());
        CHECK(c.info(i).path[1] == 1);
        CHECK(c.result(i, kA, ok, second) == AGES_OK);
        CHECK(!c.tick(0.1f).empty());
        CHECK(c.info(i).path[1] == 2);

        // b's task is new; the root's was never left, so its number still holds.
        CHECK(c.activation(i, kB) > second);
        CHECK(c.activation(i, kRootTask) == root);
        CHECK(c.result(i, kRootTask, ok, root) == AGES_OK);
        CHECK(!c.tick(0.1f).empty());
    }
    {
        // Numbering goes on across save/load and across a changed asset.
        Ctx c;
        CHECK(c.add_asset(1, asset(3)) == AGES_OK);
        const ages_hsm_instance i = c.create(1);
        c.tick(0.1f);
        const uint32_t first = c.activation(i, kA);
        c.post(i, "again");
        c.tick(0.1f);
        const uint32_t second = c.activation(i, kA);
        const Bytes state = test::save_state(g_desc, c.ctx);

        Ctx loaded;
        CHECK(loaded.add_asset(1, asset(3)) == AGES_OK);
        CHECK(g_desc->state_load(loaded.ctx, state.data(), state.size()) == AGES_OK);
        CHECK(loaded.result(i, kA, ok, first) == AGES_OK);
        CHECK(loaded.tick(0.1f).empty());
        CHECK(loaded.result(i, kA, ok, second) == AGES_OK);
        CHECK(!loaded.tick(0.1f).empty());
        CHECK(loaded.activation(i, kB) > second);

        test::g_quiet = true;
        CHECK(c.add_asset(1, asset(4)) == AGES_OK);  // restarts the instance
        test::g_quiet = false;
        c.tick(0.1f);
        const uint32_t third = c.activation(i, kA);
        CHECK(third > second);
        CHECK(c.result(i, kA, ok, second) == AGES_OK);
        CHECK(c.tick(0.1f).empty());
        CHECK(c.result(i, kA, ok, third) == AGES_OK);
        CHECK(!c.tick(0.1f).empty());
    }
}

// Completion transitions compete by priority like all the others.
void test_completion_priority()
{
    using assets::Builder;
    // root { a(task), by_leaf, by_root, by_event }: a's task ends, and maybe an
    // event arrives in the same tick. Returns the state that was chosen.
    enum { kA = 1, kByLeaf, kByRoot, kByEvent };
    auto run = [](bool fail, int leaf, int root_p, int event, bool post, bool leaf_blocked) {
        const int32_t trigger = fail ? AGES_HSM_TRIGGER_TASKS_FAILED : AGES_HSM_TRIGGER_TASKS_SUCCEEDED;
        Builder b;
        const uint32_t root = b.state("root", AGES_HSM_NONE);
        const uint32_t a = b.state("a", root), by_leaf = b.state("by_leaf", root), by_root = b.state("by_root", root),
                       by_event = b.state("by_event", root);
        const uint32_t zero = b.param(AGES_HSM_TYPE_I32, 0);
        for (uint32_t s : { a, by_leaf, by_root, by_event })
            b.task(s, 1);
        if (leaf_blocked) b.enter_if(by_leaf, zero, AGES_HSM_OP_NE, AGES_HSM_TYPE_I32, 0);
        b.on(a, trigger, by_leaf, leaf);
        b.on(a, AGES_HSM_TRIGGER_EVENT, by_event, event, "go");
        b.on(root, trigger, by_root, root_p);
        Ctx c;
        CHECK(c.add_asset(1, b.build()) == AGES_OK);
        const ages_hsm_instance i = c.create(1);
        c.tick(0.1f);
        if (post) CHECK(c.post(i, "go") == AGES_OK);
        CHECK(c.result(i, 0, fail ? AGES_HSM_TASK_FAILED : AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
        c.tick(0.1f);
        return c.info(i).path[1];
    };
    for (int f = 0; f < 2; ++f) {
        const bool fail = f != 0;
        CHECK(run(fail, 0, 0, 0, false, false) == kByLeaf);   // tie: the deeper state
        CHECK(run(fail, 0, 1, 0, false, false) == kByRoot);   // a higher one above wins
        CHECK(run(fail, 1, 0, 0, false, false) == kByLeaf);
        CHECK(run(fail, -1, 0, 0, false, false) == kByRoot);
        CHECK(run(fail, 0, 0, 0, true, false) == kByEvent);   // tie: the event
        CHECK(run(fail, 1, 0, 0, true, false) == kByLeaf);    // completion outranks it
        CHECK(run(fail, 0, 2, 1, true, false) == kByRoot);
        CHECK(run(fail, 1, 1, 1, true, false) == kByEvent);
        CHECK(run(fail, 1, 1, 2, true, false) == kByEvent);
        CHECK(run(fail, -2, -2, -1, true, false) == kByEvent);
        CHECK(run(fail, 2, 1, 0, false, true) == kByRoot);    // unselectable: next best
        CHECK(run(fail, 2, 0, 1, true, true) == kByEvent);
    }
    // On one state: the first of the highest priority, not the first listed.
    Builder b;
    const uint32_t root = b.state("root", AGES_HSM_NONE);
    const uint32_t a = b.state("a", root), x = b.state("x", root), y = b.state("y", root), z = b.state("z", root);
    for (uint32_t s : { a, x, y, z })
        b.task(s, 1);
    b.on(a, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, x, 0);
    b.on(a, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, y, 1);
    b.on(a, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, z, 1);
    Ctx c;
    CHECK(c.add_asset(1, b.build()) == AGES_OK);
    const ages_hsm_instance i = c.create(1);
    c.tick(0.1f);
    CHECK(c.result(i, 0, AGES_HSM_TASK_SUCCEEDED) == AGES_OK);
    c.tick(0.1f);
    CHECK(c.info(i).path[1] == y);
}

void test_fuzz()
{
    test::g_quiet = true;
    const Bytes good = village::asset();
    test::Random rng(77);
    {
        Ctx c;
        uint32_t accepted = 0;
        for (int i = 0; i < 100000; ++i) {
            const Bytes bad = test::mutate(good, rng);
            const ages_cview v = { bad.data(), bad.size(), 1, 0 };
            if (g_api->asset_register(c.ctx, 5, v) != AGES_OK) continue;
            ++accepted;
            // An accepted mutant must also run safely.
            const ages_hsm_instance in = c.create(5);
            for (int t = 0; t < 6; ++t) {
                c.post(in, t % 2 ? "wake" : "alarm");
                c.result(in, rng.below(8), 1 + int(rng.below(2)));
                c.tick(0.6f);
            }
            test::save_state(g_desc, c.ctx);
            CHECK(g_api->instance_destroy(c.ctx, in) == AGES_OK);
            CHECK(g_api->asset_unregister(c.ctx, 5) == AGES_OK);
        }
        printf("  asset fuzz: %u of 100000 mutants were still valid\n", accepted);
    }
    {
        Bytes state;
        {
            Ctx c;
            const auto all = spawn(c, 12);
            for (uint32_t t = 0; t < 30; ++t) {
                feed(c, all, t, 3);
                c.tick(0.1f);
            }
            state = test::save_state(g_desc, c.ctx);
        }
        Ctx c;
        CHECK(c.add_asset(1, village::asset()) == AGES_OK);
        CHECK(c.add_asset(2, village::asset(true)) == AGES_OK);
        uint32_t accepted = 0;
        for (int i = 0; i < 100000; ++i) {
            Bytes bad = test::mutate(state, rng);
            if (i % 4) test::reseal(bad); // most mutants get past the CRC
            if (g_desc->state_load(c.ctx, bad.data(), bad.size()) != AGES_OK) {
                CHECK(c.count() == 0);
                continue;
            }
            ++accepted;
            if (c.count()) c.tick(0.1f);
            // Reset to empty for the next round.
            g_desc->shutdown(c.ctx);
            CHECK(g_desc->init(test::host(), &c.ctx) == AGES_OK);
            c.add_asset(1, village::asset());
            c.add_asset(2, village::asset(true));
        }
        printf("  state fuzz: %u of 100000 mutants loaded\n", accepted);
    }
    test::g_quiet = false;
}

void test_speed()
{
    const uint32_t n = 10000;
    Ctx c;
    const auto all = spawn(c, n);
    std::vector<ages_hsm_cmd> cmds(size_t(n) * AGES_HSM_MAX_CMDS_PER_TICK);
    const ages_view v = { cmds.data(), cmds.size(), sizeof(ages_hsm_cmd), 0 };
    double total = 0, worst = 0;
    const uint32_t ticks = 200;
    for (uint32_t t = 0; t < ticks; ++t) {
        feed(c, all, t, 9);
        uint32_t count = 0;
        const double t0 = test::now_ms();
        CHECK(g_api->tick_range(c.ctx, 0.1f, 0, n, &v, &count) == AGES_OK);
        const double ms = test::now_ms() - t0;
        total += ms;
        if (t > 0 && ms > worst) worst = ms;
    }
    printf("  tick_range, %u instances: mean %.3f ms, worst %.3f ms\n", n, total / ticks, worst);
    if (test::timing_enforced()) CHECK(total / ticks <= 2.0);
}

} // namespace

int main(int argc, char** argv)
{
    g_desc = ages_plugin_get(AGES_ABI_MAJOR);
    if (!g_desc) return 1;
    g_api = static_cast<const ages_hsm_api*>(g_desc->api);
    const bool skip_fuzz = argc > 1 && !strcmp(argv[1], "--no-fuzz");

    test::section("hsm golden command trace", test_golden);
    test::section("hsm handles, limits and asset replacement", test_behaviour);
    test::section("hsm selection, priority and completion rules", test_rules);
    test::section("hsm late results never land on a re-entered task", test_activations);
    test::section("hsm completion transitions respect priority", test_completion_priority);
    test::section("hsm 1 range equals 8 threaded ranges (10k instances)", test_parallel);
    test::section("hsm save/load equals uninterrupted run; unknown chunks", test_state);
    if (!skip_fuzz) test::section("hsm 100k mutated asset and state blobs", test_fuzz);
    test::section("hsm tick speed", test_speed);
    test::section("hsm no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
