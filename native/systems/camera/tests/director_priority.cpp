// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "camera_test.hpp"

int main()
{
    test::section("the highest matching rule wins, the first on a tie, else the default", [] {
        ages_camera_rule rules[3] = {{1, 10, 0, 0, 100, 0}, {5, 0, 11, 0, 200, 0}, {5, 10, 0, 0, 300, 0}};
        ages_camera_epic_set set = {};
        set.rules = rules;
        set.rule_count = 3;
        set.default_rig = 7;
        ages_camera_epic_context c = {};
        CHECK(ages_camera_epic_director_select(&set, &c, nullptr, 0) == 200u);
        c.tag_count = 1;
        c.tags[0] = 11; // blocks the second rule
        CHECK(ages_camera_epic_director_select(&set, &c, nullptr, 0) == 7u);
        c.tags[0] = 10;
        CHECK(ages_camera_epic_director_select(&set, &c, nullptr, 0) == 200u); // listed before the third
        rules[1].priority = 0;
        CHECK(ages_camera_epic_director_select(&set, &c, nullptr, 0) == 300u);
    });
    test::section("the newest context wins a priority tie; disabled ones never win", [] {
        ages_camera_epic_context c[3] = {};
        c[0].order = 1;
        c[1].order = 2;
        c[2].order = 3;
        c[2].flags = AGES_CAMERA_CONTEXT_DISABLED;
        CHECK(ages_camera_epic_pick_context(c, 3) == 1);
        c[0].priority = 1;
        CHECK(ages_camera_epic_pick_context(c, 3) == 0);
        CHECK(ages_camera_epic_pick_context(c, 0) == -1);
    });
    return test::done();
}
