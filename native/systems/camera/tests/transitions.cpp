// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Search order: old rig's exit, old set shared, new rig's enter, new set shared.
#include "camera_test.hpp"

int main()
{
    test::section("transitions match in order and by name and tag", [] {
        ages_camera_rig from = test::rig_of("a", AGES_CAMERA_LAYER_MAIN, 0, 0);
        ages_camera_rig to = test::rig_of("b", AGES_CAMERA_LAYER_MAIN, 0, 0);
        from.first_exit = 0;
        from.exit_count = 1;
        from.tag_count = 1;
        from.tags[0] = 5;
        to.first_enter = 2;
        to.enter_count = 1;
        ages_camera_transition t[4] = {}; // exit, old shared, enter, new shared
        ages_camera_epic_set old_set = {}, new_set = {};
        old_set.transitions = t;
        old_set.transition_count = 4;
        old_set.first_shared_transition = 1;
        old_set.shared_transition_count = 1;
        new_set = old_set;
        new_set.first_shared_transition = 3;
        const auto find = [&] { return ages_camera_epic_find_transition(&old_set, &from, &new_set, &to); };
        CHECK(find() == &t[0]);
        t[0].to_rig = 999;
        CHECK(find() == &t[1]);
        t[1].from_tag = 6; // the old rig does not have it
        CHECK(find() == &t[2]);
        t[2].from_tag = 5;
        CHECK(find() == &t[2]);
        t[2].from_rig = 999;
        CHECK(find() == &t[3]);
        t[3].to_tag = 1;
        CHECK(find() == nullptr);
    });
    return test::done();
}
