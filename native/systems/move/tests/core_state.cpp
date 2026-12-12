// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blobs: byte-exact round trips, refusal mid-tick, and a loaded context
// that continues exactly like the original.
#include "core_common.hpp"

using namespace rig;

namespace {

void script(Rig& r)
{
    r.make_world();
    r.populate();
    for (int t = 0; t < 60; ++t) r.step();
    // Things still pending must survive: a future command and a future input.
    ages_move_command c = {};
    c.character = r.characters[2];
    c.tick = r.tick_number + 20;
    c.type = AGES_MOVE_CMD_SET_MODE;
    c.mode = ages_name_id("flying");
    CHECK(api()->commands_queue(r.ctx, &c, 1, nullptr) == AGES_OK);
    ages_move_input_write w = {};
    w.character = r.characters[3];
    w.tick = r.tick_number + 10;
    w.input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
    w.input.flags = AGES_MOVE_INPUT_JUMP_JUST_PRESSED;
    CHECK(api()->inputs_write(r.ctx, &w, 1) == AGES_OK);
    const uint32_t tags[] = {5, 0, 6, 5};
    CHECK(api()->tags_define(r.ctx, r.world, tags, 2) == AGES_OK);
}

ages_result load(ages_plugin_ctx* ctx, const Bytes& blob)
{
    return desc()->state_load(ctx, blob.data(), blob.size());
}

}  // namespace

int main()
{
    test::section("ages_move_core_state", [] {
        Rig original;
        script(original);
        const Bytes saved = original.save();

        Rig copy;
        CHECK(load(copy.ctx, saved) == AGES_OK);
        CHECK(copy.save() == saved);
        copy.world = original.world;
        copy.characters = original.characters;
        copy.tick_number = original.tick_number;
        for (int t = 0; t < 100; ++t) {
            original.step();
            copy.step();
            CHECK(same_states(original.states(), copy.states()));
        }
        CHECK(original.save() == copy.save());

        // A context that already has a world refuses to load.
        CHECK(load(copy.ctx, saved) == AGES_ERR_STATE);

        // Saving is refused between tick_begin and tick_end.
        const uint32_t n = original.begin_tick();
        Bytes out;
        const ages_writer w = {&out, test::write_bytes};
        CHECK(desc()->state_save(original.ctx, &w) == AGES_ERR_STATE);
        original.rounds(n);
        CHECK(desc()->state_save(original.ctx, &w) == AGES_ERR_STATE);
        original.end_tick(n);
        CHECK(desc()->state_save(original.ctx, &w) == AGES_OK);

        // A character with start_mode 0 is in a real mode from the start, so the
        // blob loads while its first history slot is still there.
        for (int ticks : {0, 1}) {
            Rig young, into;
            young.make_world();
            young.add(-15, 0, 2);
            for (int t = 0; t < ticks; ++t) young.step();
            CHECK(young.states()[0].mode != 0);
            CHECK(load(into.ctx, young.save()) == AGES_OK);
        }

        // The sets must be registered first.
        Rig bare;
        CHECK(api()->asset_unregister(bare.ctx, kSet) == AGES_OK);
        CHECK(load(bare.ctx, saved) == AGES_ERR_NOT_FOUND);
        CHECK(add_set(bare.ctx, kSet, cook_set(bare.ctx)) == AGES_OK);
        CHECK(load(bare.ctx, saved) == AGES_OK);  // the failed load left it empty

        // Unknown chunks: skipped, unless required.
        Rig other, strict;
        CHECK(load(other.ctx, test::add_chunk(saved, 0)) == AGES_OK);
        CHECK(load(strict.ctx, test::add_chunk(saved, AGES_CHUNK_REQUIRED)) == AGES_ERR_CORRUPT_DATA);
    });
    return test::g_failures ? 1 : 0;
}
