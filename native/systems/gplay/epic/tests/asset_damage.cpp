// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: the cooked layouts of ages/epic/ages_gplay_defs.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// GP-A-7: truncated and damaged blobs of every asset kind are refused or
// harmless. Condition queries are covered in tests/test_cond.cpp.

#include "../../tests/gplay_test.hpp"

using namespace gptest;

namespace {

void damage(Library& lib, const Bytes& good)
{
    CHECK(lib.add(1, good) == AGES_OK);
    CHECK(lib.api->asset_unregister(lib.ctx, 1) == AGES_OK);
    for (size_t n = 0; n < good.size(); ++n)
        CHECK(lib.add(1, Bytes(good.begin(), good.begin() + long(n))) != AGES_OK);
    for (size_t i = 0; i < good.size(); ++i) {
        Bytes bad = good;
        bad[i] ^= 0xFF;
        if (lib.add(1, bad) == AGES_OK) CHECK(lib.api->asset_unregister(lib.ctx, 1) == AGES_OK);
    }
}

}  // namespace

int main()
{
    Library lib;

    const ages_gplay_target_header th = {AGES_GPLAY_TARGET_MAGIC, AGES_GPLAY_ASSET_VERSION,
                                         uint32_t(sizeof(th) + sizeof(ages_gplay_target_task_def) + 4u), 1, 1, 0};
    ages_gplay_target_task_def task = {};
    task.type = AGES_GPLAY_TASK_FILTER_CLASS;
    task.required_count = 1;
    Bytes preset;
    append(preset, th);
    append(preset, task);
    append(preset, uint32_t(9));
    damage(lib, preset);

    ages_gplay_interaction_header ih = {};
    ih.magic = AGES_GPLAY_INTERACTION_MAGIC;
    ih.version = AGES_GPLAY_ASSET_VERSION;
    ih.total_size = uint32_t(sizeof(ih) + sizeof(ages_gplay_interaction_task_def));
    ih.task_count = 1;
    ih.flags = AGES_GPLAY_INTERACTION_BEHAVIOR;
    ages_gplay_interaction_task_def itask = {};
    itask.task_kind = 1;
    itask.type = AGES_GPLAY_ITASK_MODIFY_SLOT_TAG;
    Bytes interaction;
    append(interaction, ih);
    append(interaction, itask);
    damage(lib, interaction);

    const ages_gplay_object_header oh = {AGES_GPLAY_OBJECT_MAGIC, AGES_GPLAY_ASSET_VERSION,
                                         uint32_t(sizeof(oh) + sizeof(ages_gplay_object_slot_def)
                                                  + sizeof(ages_gplay_slot_link_def)),
                                         1, 1, 0};
    ages_gplay_object_slot_def slot = {};
    slot.link_count = 1;
    const ages_gplay_slot_link_def link = {5, 0};
    Bytes object;
    append(object, oh);
    append(object, slot);
    append(object, link);
    damage(lib, object);

    const ages_gplay_bind_header bh = {AGES_GPLAY_BIND_MAGIC, AGES_GPLAY_ASSET_VERSION,
                                       uint32_t(sizeof(bh) + sizeof(ages_gplay_bind_copy_def)), 1, 2, 0};
    const ages_gplay_bind_copy_def copy = {0, 1, 0, 0, AGES_GPLAY_COPY_PLAIN, 4};
    Bytes batch;
    append(batch, bh);
    append(batch, copy);
    damage(lib, batch);

    printf("AGES-PASS GP-A-7 damaged targeting, interaction, object and copy assets\n");
    return 0;
}
