// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Writes the settings the CLI motion scenario passes (native/hosts/cli/
// scenarios_motion_settings.h) as desc images, so the host never includes the
// derived ages_motion_defs.h. Fails when the checked-in file is stale; run with
// AGES_WRITE_HOST_SETTINGS=1 to rewrite it.
#include <stddef.h>
#include <stdlib.h>

#include <new>

#include "ages/epic/ages_motion_defs.h"
#include "hosts/cli/desc_image_writer.hpp"
#include "hosts/cli/scenarios_motion_content.h"

// ages_animcore's cxx_shim.cpp makes operator delete call free; pair it with a
// malloc operator new so the writer's vectors and strings are sanitizer-clean.
void* operator new(std::size_t size)
{
    if (void* p = malloc(size ? size : 1)) return p;
    abort();
}

namespace {

using descimage::Image;

// Trajectory and pose channels over the scenario's biped.
Image schema()
{
    ages_mm_traj_sample samples[4] = {};
    const float offsets[4] = {-1.0f / 3.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f};
    for (int i = 0; i < 4; ++i) {
        samples[i].offset = offsets[i];
        samples[i].features =
            AGES_MM_TRAJ_POSITION_HORIZONTAL | AGES_MM_TRAJ_VELOCITY_DIR_HORIZONTAL | AGES_MM_TRAJ_FACING_HORIZONTAL;
        samples[i].weight = 1.0f;
    }
    const ages_mm_bone bones[3] = {{4, AGES_MM_BONE_POSITION | AGES_MM_BONE_VELOCITY, 1.0f, 0},
                                   {7, AGES_MM_BONE_POSITION | AGES_MM_BONE_VELOCITY, 1.0f, 0},
                                   {1, AGES_MM_BONE_VELOCITY, 0.5f, 0}};
    ages_mm_channel_desc channels[2] = {};
    for (ages_mm_channel_desc& c : channels) {
        c.parent = -1;
        c.bone = AGES_ANIM_NO_BONE;
        c.origin_bone = AGES_ANIM_NO_BONE;
    }
    channels[0].kind = AGES_MM_CH_TRAJECTORY;
    channels[0].weight = 2.0f;
    channels[0].input_query_pose = AGES_MM_QUERY_CHARACTER_POSE;
    channels[0].count = 4;
    channels[1].kind = AGES_MM_CH_POSE;
    channels[1].weight = 1.0f;
    channels[1].input_query_pose = AGES_MM_QUERY_CONTINUING_POSE;
    channels[1].count = 3;

    ages_mm_schema_desc d = {};
    d.size = sizeof d;
    d.version = AGES_MM_SCHEMA_DESC_VERSION;
    d.sample_rate = 30.0f;
    d.preprocessor = AGES_MM_PREPROCESS_NORMALIZE;
    d.channel_count = 2;
    d.mirror_axis = AGES_AXIS_RIGHT;

    Image image;
    const uint32_t root = image.put(d);
    const uint32_t chans = image.put_array(channels, 2);
    image.link(root + offsetof(ages_mm_schema_desc, channels), chans);
    image.link(chans + offsetof(ages_mm_channel_desc, samples), image.put_array(samples, 4));
    image.link(chans + sizeof(ages_mm_channel_desc) + offsetof(ages_mm_channel_desc, bones), image.put_array(bones, 3));
    image.link(root + offsetof(ages_mm_schema_desc, mirror_bones), image.put_array(kMirrorBones, BONES));
    return image;
}

// Every clip, the fourth also mirrored; PCA and KD-tree search.
Image database()
{
    ages_mm_db_entry entries[CLIPS] = {};
    for (int i = 0; i < CLIPS; ++i) {
        entries[i].clip = CLIP_ID + uint64_t(i);
        entries[i].mirror = i == 3 ? AGES_MM_MIRROR_BOTH : AGES_MM_MIRROR_ORIGINAL;
    }
    ages_mm_database_desc d = {};
    d.size = sizeof d;
    d.version = AGES_MM_DATABASE_DESC_VERSION;
    d.schema = SCHEMA_ID;
    d.entry_count = CLIPS;
    d.search_mode = AGES_MM_SEARCH_PCA_KDTREE;
    d.pca_components = 4;
    d.kdtree_leaf_size = 16;
    d.kdtree_query_neighbors = 200;
    d.continuing_pose_cost_bias = -0.01f;
    d.looping_cost_bias = -0.005f;
    Image image;
    const uint32_t root = image.put(d);
    image.link(root + offsetof(ages_mm_database_desc, entries), image.put_array(entries, CLIPS));
    return image;
}

// Character i uses settings i % 12: search throttling every fourth, a play-rate
// range every third, inertial blending every second.
Image character(int i)
{
    ages_mm_character_settings s = {};
    s.size = sizeof s;
    s.version = AGES_MM_CHARACTER_SETTINGS_VERSION;
    s.blend_time = 0.2f;
    s.max_active_blends = 4;
    s.pose_reselect_history = 0.3f;
    s.search_throttle_time = i % 4 == 3 ? 0.1f : 0.0f;
    s.play_rate_min = i % 3 == 2 ? 0.8f : 1.0f;
    s.play_rate_max = i % 3 == 2 ? 1.2f : 1.0f;
    s.flags = i % 2 ? AGES_MM_CHAR_INERTIAL_BLEND : 0u;
    Image image;
    image.put(s);
    return image;
}

// Inertializer i uses method i % 2; the other fields take the defaults.
Image inertializer(int method)
{
    ages_inertializer_settings s = {};
    s.size = sizeof s;
    s.version = AGES_INERTIALIZER_SETTINGS_VERSION;
    s.method = method ? AGES_INERTIAL_METHOD_DEAD_BLEND : AGES_INERTIAL_METHOD_INERTIALIZE;
    s.default_duration = 0.25f;
    Image image;
    image.put(s);
    return image;
}

}  // namespace

int main()
{
    std::string body = schema().emit("motion_schema") + database().emit("motion_database");
    std::string list = "static const desc_image* const motion_character_settings[12] = {";
    for (int i = 0; i < 12; ++i) {
        const std::string name = "motion_character_settings_" + std::to_string(i);
        body += character(i).emit(name);
        list += (i ? ",\n    &" : "\n    &") + name;
    }
    body += list + "\n};\n";
    body += inertializer(0).emit("motion_inertializer_settings_0") + inertializer(1).emit("motion_inertializer_settings_1");
    body += "static const desc_image* const motion_inertializer_settings[2] = {&motion_inertializer_settings_0, "
            "&motion_inertializer_settings_1};\n";
    const std::string banner =
        "/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */\n"
        "/* Generated by native/systems/motion/tests/host_settings.cpp: do not edit; rerun\n"
        " * that test with AGES_WRITE_HOST_SETTINGS=1. The schema and database cook inputs and\n"
        " * the character and inertializer settings of scenarios_motion.c, as desc images of\n"
        " * the structs in the derived ages_motion_defs.h. */\n"
        "#include \"desc_image.h\"\n\n";
    return descimage::write_or_check(AGES_TEST_DATA_DIR "/../../../hosts/cli/scenarios_motion_settings.h", banner,
                                     body);
}
