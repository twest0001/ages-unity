// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Null, stale and destroyed handles are refused everywhere, and bad arguments
// are refused without side effects.
#include "core_common.hpp"

using namespace rig;

namespace {

void character_calls(Rig& r, ages_move_character c, ages_result expected)
{
    const ages_move_api* a = api();
    ages_move_sync_state s = {};
    s.mode = ages_name_id("falling");
    uint32_t n = 0, tags[8];
    CHECK(a->character_set_capsule(r.ctx, c, ages_move_capsule{0.3f, 0.8f}) == expected);
    CHECK(a->character_set_state(r.ctx, c, &s) == expected);
    CHECK(a->character_tags(r.ctx, c, tags, 8, &n) == expected);
    CHECK(a->history_read(r.ctx, c, 0, &s) == expected);
    ages_move_input_write w = {};
    w.character = c;
    w.tick = AGES_MOVE_NO_TICK;
    CHECK(a->inputs_write(r.ctx, &w, 1) == expected);
    ages_move_command cmd = {};
    cmd.character = c;
    cmd.tick = AGES_MOVE_NO_TICK;
    cmd.type = AGES_MOVE_CMD_CANCEL_TAG;
    cmd.tag = 1;
    uint32_t id = 99;
    CHECK(a->commands_queue(r.ctx, &cmd, 1, &id) == expected);
    CHECK(id == 0);
    CHECK(a->character_destroy(r.ctx, c) == expected);
}

void world_calls(Rig& r, ages_move_world w, ages_result expected)
{
    const ages_move_api* a = api();
    ages_move_world_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_MOVE_WORLD_STATS_VERSION;
    ages_move_character c = {0};
    ages_move_character_desc d = Rig::character_desc(r.toy, 0, 0, 0);
    ages_move_body_pose pose = {};
    ages_move_event events[8];
    const ages_view ev = {events, 8, sizeof(events[0]), 0};
    uint32_t n = 0;
    CHECK(a->tags_define(r.ctx, w, nullptr, 0) == expected);
    CHECK(a->world_set_query_provider(r.ctx, w, nullptr) == expected);
    CHECK(a->world_stats(r.ctx, w, &stats) == expected);
    CHECK(a->character_create(r.ctx, w, &d, &c) == expected);
    CHECK(c.id == 0);
    CHECK(a->characters_list(r.ctx, w, nullptr, 0, &n) == expected);
    CHECK(a->bodies_write(r.ctx, w, AGES_MOVE_NO_TICK, &pose, 0) == expected);
    CHECK(a->tick_begin(r.ctx, w, 0, 0, &n) == expected);
    const ages_move_step_packet step = {w, 0, 0, nullptr};
    CHECK(a->step_range(r.ctx, &step, 0, 0, &n) == expected);
    const ages_move_resolve_packet resolve = {w, nullptr, nullptr};
    CHECK(a->resolve_range(r.ctx, &resolve, 0, 0) == expected);
    CHECK(a->tick_end(r.ctx, w, &ev, &n) == expected);
    CHECK(a->sync_states(r.ctx, w, &ev) == expected);
    CHECK(a->body_pose_at(r.ctx, w, 1, 0, &pose) == expected);
    const ages_move_present_packet present = {w, 0.5f, 0.0f, nullptr};
    CHECK(a->present_range(r.ctx, &present, 0, 0) == expected);
    CHECK(a->world_destroy(r.ctx, w) == expected);
}

}  // namespace

int main()
{
    test::section("ages_move_core_handles", [] {
        const ages_move_api* a = api();
        Rig r;
        r.make_world();
        const ages_move_character first = r.add(0, 0, 0);
        const ages_move_character second = r.add(2, 0, 0);

        CHECK(a->asset_unregister(r.ctx, kSet) == AGES_ERR_STATE);  // in use
        CHECK(a->asset_unregister(r.ctx, 12345) == AGES_ERR_NOT_FOUND);

        character_calls(r, ages_move_character{0}, AGES_ERR_INVALID_HANDLE);
        character_calls(r, ages_move_character{first.id + (1ull << 32)}, AGES_ERR_INVALID_HANDLE);
        character_calls(r, ages_move_character{1000}, AGES_ERR_INVALID_HANDLE);
        CHECK(a->character_destroy(r.ctx, first) == AGES_OK);
        character_calls(r, first, AGES_ERR_INVALID_HANDLE);

        // The slot is reused under a new generation; the old id stays dead.
        const ages_move_character third = r.add(4, 0, 0);
        CHECK(third.id != first.id);
        character_calls(r, first, AGES_ERR_INVALID_HANDLE);
        uint32_t n = 0;
        ages_move_character list[4];
        CHECK(a->characters_list(r.ctx, r.world, list, 4, &n) == AGES_OK && n == 2);
        CHECK(list[0].id == second.id && list[1].id == third.id);  // creation order
        CHECK(a->characters_list(r.ctx, r.world, list, 1, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 2);

        // Destroying a character in the middle of a tick drops its answers only.
        r.begin_tick();
        std::vector<ages_move_query> q(2 * AGES_MOVE_MAX_QUERIES_PER_ROUND);
        const ages_view v = {q.data(), q.size(), sizeof(q[0]), 0};
        const ages_move_step_packet p = {r.world, 0, 0, &v};
        uint32_t total = 0;
        CHECK(a->step_range(r.ctx, &p, 0, 2, &total) == AGES_OK && total > 0);
        CHECK(a->character_destroy(r.ctx, second) == AGES_OK);
        std::vector<ages_move_query_result> results(total);
        const ages_cview qs = {q.data(), total, sizeof(q[0]), 0};
        const ages_cview rs = {results.data(), total, sizeof(results[0]), 0};
        const ages_move_resolve_packet resolve = {r.world, &qs, &rs};
        CHECK(a->resolve_range(r.ctx, &resolve, 0, total) == AGES_OK);
        r.end_tick(2);

        // Bad descs.
        ages_move_character c = {0};
        ages_move_character_desc d = Rig::character_desc(r.toy, 0, 0, 0);
        d.set_id = 999;
        CHECK(a->character_create(r.ctx, r.world, &d, &c) == AGES_ERR_NOT_FOUND);
        d = Rig::character_desc(r.toy, 0, 0, 0);
        d.capsule.half_height = 0.1f;
        CHECK(a->character_create(r.ctx, r.world, &d, &c) == AGES_ERR_INVALID_ARG);
        d = Rig::character_desc(r.toy, 0, 0, 0);
        d.position.x = __builtin_nanf("");
        CHECK(a->character_create(r.ctx, r.world, &d, &c) == AGES_ERR_INVALID_ARG);
        ages_move_world_desc wd = {};
        ages_move_world w = {0};
        CHECK(a->world_create(r.ctx, &wd, &w) == AGES_ERR_INVALID_ARG);
        CHECK(a->tick_begin(r.ctx, r.world, 77, 0, &n) == AGES_ERR_INVALID_ARG);
        CHECK(a->tick_begin(r.ctx, r.world, r.tick_number, AGES_MOVE_TICK_RESIM, &n) == AGES_ERR_STATE);
        CHECK(a->tick_end(r.ctx, r.world, nullptr, &n) == AGES_ERR_STATE);

        world_calls(r, ages_move_world{0}, AGES_ERR_INVALID_HANDLE);
        const ages_move_world gone = r.world;
        CHECK(a->world_destroy(r.ctx, gone) == AGES_OK);
        world_calls(r, gone, AGES_ERR_INVALID_HANDLE);
        character_calls(r, third, AGES_ERR_INVALID_HANDLE);
        CHECK(a->asset_unregister(r.ctx, kSet) == AGES_OK);
    });
    return test::g_failures ? 1 : 0;
}
