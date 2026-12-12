// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayInteractions/Source/GameplayInteractionsModule/Private/StateTree/
//           GameplayInteraction{ModifySlotTag,SendSlotEvent,SetSlotEnabled}Task.cpp (the policies);
//           Engine/Plugins/Experimental/GameplayBehaviors/Source/GameplayBehaviorsModule/Private/
//           GameplayBehaviorSubsystem.cpp (registry order, StopBehavior);
//           Engine/Plugins/Runtime/GameplayBehaviorSmartObjects (behavior ending during its trigger)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// Sessions, task policies and the behavior registry through the public table.
// Written before the implementation: fails until track C is in.

#include <algorithm>

#include "../../tests/gplay_test.hpp"

using namespace gptest;

namespace {

constexpr uint32_t kTag = 100u, kSent = 200u;
constexpr uint64_t kInteraction = 1, kAgent = 50, kObject = 60, kClaim = 70, kBehaviorDef = 80, kMachine = 90;

typedef std::vector<ages_gplay_cmd> Commands;

Commands drain(Library& lib)
{
    Commands all;
    ages_gplay_cmd buffer[16];
    uint32_t n = 16;
    while (n == 16) {
        n = 0;
        CHECK(lib.api->commands_drain(lib.ctx, lib.world, buffer, 16, &n) == AGES_OK);
        all.insert(all.end(), buffer, buffer + n);
    }
    return all;
}

std::vector<uint32_t> kinds(const Commands& c)
{
    std::vector<uint32_t> k;
    for (const auto& x : c) k.push_back(x.kind);
    return k;
}

const ages_gplay_cmd* find(const Commands& c, uint32_t kind, uint32_t tag = 0)
{
    for (const auto& x : c)
        if (x.kind == kind && (!tag || x.tag == tag)) return &x;
    return nullptr;
}

Bytes interaction(uint32_t flags, const std::vector<ages_gplay_interaction_task_def>& tasks)
{
    ages_gplay_interaction_header h = {};
    h.magic = AGES_GPLAY_INTERACTION_MAGIC;
    h.version = AGES_GPLAY_ASSET_VERSION;
    h.total_size = uint32_t(sizeof(h) + tasks.size() * sizeof(ages_gplay_interaction_task_def));
    h.task_count = uint32_t(tasks.size());
    h.flags = flags;
    if (flags == AGES_GPLAY_INTERACTION_BEHAVIOR) h.behavior_def_id = kBehaviorDef;
    else h.hsm_asset_id = kMachine;
    Bytes b;
    append(b, h);
    for (const auto& t : tasks) append(b, t);
    return b;
}

ages_gplay_interaction_task_def task(uint32_t kind, uint32_t type, uint32_t policy, uint32_t tag)
{
    ages_gplay_interaction_task_def t = {};
    t.task_kind = kind;
    t.type = type;
    t.policy = policy;
    t.tag = tag;
    return t;
}

ages_gplay_session begin(Library& lib, bool slot_has_tag = false, uint32_t enabled = 1, uint32_t flags = 0)
{
    ages_gplay_session_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_GPLAY_SESSION_DESC_VERSION;
    d.interaction_id = kInteraction;
    d.agent = kAgent;
    d.object = kObject;
    d.claim = kClaim;
    d.slot = 2;
    d.flags = flags;
    ages_gplay_slot_snapshot snapshot = {};
    snapshot.slot = 2;
    snapshot.enabled = enabled;
    if (slot_has_tag) {
        snapshot.tags.count = 1;
        snapshot.tags.ids[0] = kTag;
    }
    ages_gplay_session s = {0};
    CHECK(lib.api->session_begin(lib.ctx, lib.world, &d, &snapshot, 1, &s) == AGES_OK);
    return s;
}

void post(Library& lib, ages_gplay_session s, uint32_t kind)
{
    const ages_gplay_session_event e = {s, kind, 0};
    CHECK(lib.api->sessions_post(lib.ctx, lib.world, &e, 1) == AGES_OK);
}

void task_event(Library& lib, ages_gplay_session s, uint32_t kind, uint32_t task_kind,
                uint32_t exit_status = AGES_GPLAY_EXIT_RUNNING)
{
    const ages_gplay_task_event e = {s, kind, task_kind, task_kind, 1, exit_status, 0};
    CHECK(lib.api->tasks_post(lib.ctx, lib.world, &e, 1) == AGES_OK);
}

ages_gplay_session_info info(Library& lib, ages_gplay_session s)
{
    ages_gplay_session_info i = {};
    i.size = sizeof(i);
    i.version = AGES_GPLAY_SESSION_INFO_VERSION;
    CHECK(lib.api->session_info(lib.ctx, lib.world, s, &i) == AGES_OK);
    return i;
}

void behavior_session()
{
    Library lib;
    lib.create_world();
    CHECK(lib.add(kInteraction, interaction(AGES_GPLAY_INTERACTION_BEHAVIOR, {})) == AGES_OK);

    ages_gplay_session s = begin(lib, false, 1, AGES_GPLAY_SESSION_MOVE_TO);
    CHECK((kinds(drain(lib)) == std::vector<uint32_t>{AGES_GPLAY_CMD_MOVE_TO}));
    post(lib, s, AGES_GPLAY_SESSION_EVENT_MOVE_SUCCEEDED);
    const Commands start = drain(lib);
    CHECK((kinds(start) == std::vector<uint32_t>{AGES_GPLAY_CMD_SOBJ_USE, AGES_GPLAY_CMD_BEHAVIOR_TRIGGER}));
    CHECK(start[1].payload == kBehaviorDef && start[1].agent == kAgent && start[1].claim == kClaim);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_BEHAVIOR_STARTED);
    CHECK(info(lib, s).phase == AGES_GPLAY_PHASE_RUNNING);
    CHECK(lib.api->session_release(lib.ctx, lib.world, s) == AGES_ERR_STATE);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_BEHAVIOR_ENDED);
    const Commands end = drain(lib);
    CHECK((kinds(end) == std::vector<uint32_t>{AGES_GPLAY_CMD_SOBJ_RELEASE, AGES_GPLAY_CMD_SESSION_ENDED}));
    CHECK(end[1].value == AGES_GPLAY_RESULT_SUCCEEDED);
    CHECK(lib.api->session_release(lib.ctx, lib.world, s) == AGES_OK);

    // GP-C-2: it ends before it is reported started.
    s = begin(lib);
    drain(lib);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_BEHAVIOR_ENDED);
    const ages_gplay_cmd* ended = nullptr;
    const Commands failed = drain(lib);
    ended = find(failed, AGES_GPLAY_CMD_SESSION_ENDED);
    CHECK(ended && ended->value == AGES_GPLAY_RESULT_FAILED);
    printf("AGES-PASS GP-C-2\n");

    // GP-C-5: an external abort releases the claim, a dead claim is left alone.
    s = begin(lib);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_BEHAVIOR_STARTED);
    drain(lib);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_ABORT);
    Commands c = drain(lib);
    CHECK(find(c, AGES_GPLAY_CMD_BEHAVIOR_END) && find(c, AGES_GPLAY_CMD_BEHAVIOR_END)->value == 1);
    CHECK(find(c, AGES_GPLAY_CMD_SOBJ_RELEASE) != nullptr);
    CHECK(find(c, AGES_GPLAY_CMD_SESSION_ENDED)->tag == AGES_GPLAY_ABORT_EXTERNAL);
    s = begin(lib);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_BEHAVIOR_STARTED);
    drain(lib);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_INVALIDATED);
    c = drain(lib);
    CHECK(find(c, AGES_GPLAY_CMD_SOBJ_RELEASE) == nullptr);
    CHECK(find(c, AGES_GPLAY_CMD_SESSION_ENDED)->value == AGES_GPLAY_RESULT_ABORTED);
    CHECK(find(c, AGES_GPLAY_CMD_SESSION_ENDED)->tag == AGES_GPLAY_ABORT_INTERNAL);
    printf("AGES-PASS GP-C-5\n");
}

void machine_session()
{
    Library lib;
    lib.create_world();
    CHECK(lib.add(kInteraction, interaction(AGES_GPLAY_INTERACTION_HSM, {})) == AGES_OK);
    const ages_gplay_session s = begin(lib);
    const Commands start = drain(lib);
    CHECK((kinds(start) == std::vector<uint32_t>{AGES_GPLAY_CMD_SOBJ_USE, AGES_GPLAY_CMD_HSM_START}));
    CHECK(start[1].payload == kMachine);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_HSM_SUCCEEDED);
    const Commands end = drain(lib);
    CHECK(find(end, AGES_GPLAY_CMD_SOBJ_RELEASE) != nullptr);
    CHECK(!end.empty() && end.back().kind == AGES_GPLAY_CMD_SESSION_ENDED);
    CHECK(end.back().value == AGES_GPLAY_RESULT_SUCCEEDED);
    printf("AGES-PASS GP-C-1\n");
}

// GP-C-3: the five modify policies and four send triggers. Task kind 1 + policy
// modifies tag kTag + policy; task kind 11 + trigger sends kSent + trigger.
void policies()
{
    Library lib;
    lib.create_world();
    std::vector<ages_gplay_interaction_task_def> tasks;
    for (uint32_t p = 0; p < 5; ++p)
        tasks.push_back(task(1 + p, AGES_GPLAY_ITASK_MODIFY_SLOT_TAG, p, kTag + p));
    for (uint32_t p = 0; p < 4; ++p)
        tasks.push_back(task(11 + p, AGES_GPLAY_ITASK_SEND_SLOT_EVENT, p, kSent + p));
    for (auto& t : tasks) t.flags = AGES_GPLAY_ITASKF_EXTERNAL_STOP_IS_FAILURE;
    CHECK(lib.add(kInteraction, interaction(AGES_GPLAY_INTERACTION_HSM, tasks)) == AGES_OK);

    // 0: the state succeeds; 1: it fails; 2: it is still running (counts as not failed).
    const uint32_t exits[3] = {AGES_GPLAY_EXIT_SUCCEEDED, AGES_GPLAY_EXIT_FAILED, AGES_GPLAY_EXIT_RUNNING};
    for (uint32_t pass = 0; pass < 3; ++pass) {
        const ages_gplay_session s = begin(lib);
        drain(lib);
        for (const auto& t : tasks) task_event(lib, s, AGES_GPLAY_TASK_ENTER, t.task_kind);
        const Commands in = drain(lib);
        for (uint32_t p = 0; p < 5; ++p) {
            const bool on_enter = p == AGES_GPLAY_MODIFY_ON_ENTER_UNDO_ON_EXIT || p == AGES_GPLAY_MODIFY_ON_ENTER;
            CHECK((find(in, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag + p) != nullptr) == on_enter);
        }
        for (uint32_t p = 0; p < 4; ++p)
            CHECK((find(in, AGES_GPLAY_CMD_SLOT_EVENT, kSent + p) != nullptr) == (p == AGES_GPLAY_TRIGGER_ON_ENTER));

        for (const auto& t : tasks) task_event(lib, s, AGES_GPLAY_TASK_EXIT, t.task_kind, exits[pass]);
        const Commands out = drain(lib);
        const bool failed = pass == 1;
        CHECK(find(out, AGES_GPLAY_CMD_SLOT_TAG_REMOVE, kTag + AGES_GPLAY_MODIFY_ON_ENTER_UNDO_ON_EXIT));
        CHECK(!find(out, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag + AGES_GPLAY_MODIFY_ON_ENTER));
        CHECK(find(out, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag + AGES_GPLAY_MODIFY_ON_EXIT));
        CHECK((find(out, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag + AGES_GPLAY_MODIFY_ON_EXIT_FAILED) != nullptr) == failed);
        CHECK((find(out, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag + AGES_GPLAY_MODIFY_ON_EXIT_SUCCEEDED) != nullptr) != failed);
        CHECK(find(out, AGES_GPLAY_CMD_SLOT_EVENT, kSent + AGES_GPLAY_TRIGGER_ON_EXIT));
        CHECK((find(out, AGES_GPLAY_CMD_SLOT_EVENT, kSent + AGES_GPLAY_TRIGGER_ON_EXIT_FAILED) != nullptr) == failed);
        CHECK((find(out, AGES_GPLAY_CMD_SLOT_EVENT, kSent + AGES_GPLAY_TRIGGER_ON_EXIT_SUCCEEDED) != nullptr) != failed);
        post(lib, s, AGES_GPLAY_SESSION_EVENT_ABORT);
        drain(lib);
    }

    // An abort is a stop, which these tasks treat as failure.
    const ages_gplay_session s = begin(lib);
    for (const auto& t : tasks) task_event(lib, s, AGES_GPLAY_TASK_ENTER, t.task_kind);
    drain(lib);
    post(lib, s, AGES_GPLAY_SESSION_EVENT_ABORT);
    const Commands c = drain(lib);
    CHECK(find(c, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag + AGES_GPLAY_MODIFY_ON_EXIT_FAILED));
    CHECK(!find(c, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag + AGES_GPLAY_MODIFY_ON_EXIT_SUCCEEDED));
    printf("AGES-PASS GP-C-3\n");
}

// GP-C-4: undo restores what was there, by the mirror.
void undo()
{
    Library lib;
    lib.create_world();
    ages_gplay_interaction_task_def remove = task(1, AGES_GPLAY_ITASK_MODIFY_SLOT_TAG, 0, kTag);
    remove.tag_op = AGES_GPLAY_TAG_OP_REMOVE;
    const ages_gplay_interaction_task_def disable = task(2, AGES_GPLAY_ITASK_SET_SLOT_ENABLED, 0, 0);
    CHECK(lib.add(kInteraction, interaction(AGES_GPLAY_INTERACTION_HSM, {remove, disable})) == AGES_OK);

    for (uint32_t before = 0; before < 2; ++before) {
        const ages_gplay_session s = begin(lib, before != 0, before);
        drain(lib);
        task_event(lib, s, AGES_GPLAY_TASK_ENTER, 1);
        task_event(lib, s, AGES_GPLAY_TASK_ENTER, 2);
        const Commands in = drain(lib);
        CHECK(find(in, AGES_GPLAY_CMD_SLOT_SET_ENABLED) && find(in, AGES_GPLAY_CMD_SLOT_SET_ENABLED)->value == 0);
        task_event(lib, s, AGES_GPLAY_TASK_EXIT, 1, AGES_GPLAY_EXIT_SUCCEEDED);
        task_event(lib, s, AGES_GPLAY_TASK_EXIT, 2, AGES_GPLAY_EXIT_SUCCEEDED);
        const Commands out = drain(lib);
        CHECK((find(out, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag) != nullptr) == (before != 0));
        CHECK(find(out, AGES_GPLAY_CMD_SLOT_SET_ENABLED) && find(out, AGES_GPLAY_CMD_SLOT_SET_ENABLED)->value == before);
        post(lib, s, AGES_GPLAY_SESSION_EVENT_ABORT);
        drain(lib);
    }
    printf("AGES-PASS GP-C-4\n");
}

// GP-C-6: stop runs from the end of the registry, which removes by swap.
void behaviors()
{
    Library lib;
    lib.create_world();
    ages_gplay_behavior b[3] = {};
    const uint64_t defs[3] = {10, 10, 20};
    for (int i = 0; i < 3; ++i)
        CHECK(lib.api->behavior_begin(lib.ctx, lib.world, kAgent, defs[i], uint64_t(i), &b[i]) == AGES_OK);
    CHECK(lib.api->behavior_end(lib.ctx, lib.world, b[0]) == AGES_OK);
    CHECK(lib.api->behavior_end(lib.ctx, lib.world, b[0]) == AGES_ERR_INVALID_HANDLE);

    ages_gplay_behavior_info list[3];
    uint32_t n = 0;
    CHECK(lib.api->behaviors_list(lib.ctx, lib.world, kAgent, list, 3, &n) == AGES_OK);
    CHECK(n == 2 && list[0].behavior.id == b[2].id && list[1].behavior.id == b[1].id);

    CHECK(lib.api->behavior_stop(lib.ctx, lib.world, kAgent, 0) == AGES_OK);
    const Commands c = drain(lib);
    CHECK(c.size() == 2 && c[0].payload == b[1].id && c[1].payload == b[2].id);
    CHECK(c[0].kind == AGES_GPLAY_CMD_BEHAVIOR_END && c[0].value == 1 && c[0].session.id == 0);
    CHECK(lib.api->behaviors_list(lib.ctx, lib.world, kAgent, list, 3, &n) == AGES_OK && n == 0);
    printf("AGES-PASS GP-C-6\n");
}

// The tasks that watch the slot: listen, the two sync tasks and find-slot.
void watching_tasks()
{
    Library lib;
    lib.create_world();
    ages_gplay_interaction_task_def listen = task(1, AGES_GPLAY_ITASK_LISTEN_SLOT_EVENT, 0, 0);
    ages_gplay_interaction_task_def state = task(2, AGES_GPLAY_ITASK_SYNC_TAG_STATE, 0, kTag);
    state.event_id = 301;
    ages_gplay_interaction_task_def move = task(3, AGES_GPLAY_ITASK_SYNC_TAG_TRANSITION, 0, 111);
    move.tag_to = 112;
    move.event_id = 302;
    ages_gplay_interaction_task_def find_other = task(4, AGES_GPLAY_ITASK_FIND_SLOT, 0, 400);
    find_other.reference = AGES_GPLAY_SLOT_BY_LINK_TAG;
    find_other.out_param = 6;
    ages_gplay_interaction_task_def mark = task(5, AGES_GPLAY_ITASK_MODIFY_SLOT_TAG, 0, kTag + 1);
    mark.target_find_kind = 4;
    CHECK(lib.add(kInteraction, interaction(AGES_GPLAY_INTERACTION_HSM, {listen, state, move, find_other, mark}))
          == AGES_OK);

    // Slot 2 links to slot 1 with tag 400.
    const ages_gplay_object_header h = {AGES_GPLAY_OBJECT_MAGIC, AGES_GPLAY_ASSET_VERSION,
                                        uint32_t(sizeof(h) + 3 * sizeof(ages_gplay_object_slot_def)
                                                 + sizeof(ages_gplay_slot_link_def)),
                                        3, 1, 0};
    Bytes object;
    append(object, h);
    for (uint32_t i = 0; i < 3; ++i) {
        ages_gplay_object_slot_def slot = {};
        slot.link_count = i == 2 ? 1u : 0u;
        append(object, slot);
    }
    const ages_gplay_slot_link_def link = {400, 1};
    append(object, link);
    CHECK(lib.add(2, object) == AGES_OK);

    ages_gplay_session_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_GPLAY_SESSION_DESC_VERSION;
    d.interaction_id = kInteraction;
    d.object_def_id = 2;
    d.object = kObject;
    d.slot = 2;
    ages_gplay_slot_snapshot snapshot = {};
    snapshot.slot = 2;
    snapshot.enabled = 1;
    snapshot.tags.count = 2;
    snapshot.tags.ids[0] = kTag;
    snapshot.tags.ids[1] = 111;
    ages_gplay_session s = {0};
    CHECK(lib.api->session_begin(lib.ctx, lib.world, &d, &snapshot, 1, &s) == AGES_OK);
    drain(lib);

    for (uint32_t k = 1; k <= 5; ++k) task_event(lib, s, AGES_GPLAY_TASK_ENTER, k);
    Commands c = drain(lib);
    CHECK(!find(c, AGES_GPLAY_CMD_HSM_EVENT, 301));  // the tag is there
    CHECK(find(c, AGES_GPLAY_CMD_SLOT_EVENT, 302));  // at the "from" tag
    CHECK(!find(c, AGES_GPLAY_CMD_HSM_EVENT, 302));
    const ages_gplay_cmd* param = find(c, AGES_GPLAY_CMD_HSM_PARAM);
    CHECK(param && param->value == 6 && param->payload == 1);
    const ages_gplay_cmd* added = find(c, AGES_GPLAY_CMD_SLOT_TAG_ADD, kTag + 1);
    CHECK(added && added->slot == 1);  // on the slot that was found

    const ages_gplay_slot_event events[3] = {
        {kObject, 2, AGES_GPLAY_SLOT_EVENT_SENT, 500, 0, 77},
        {kObject, 2, AGES_GPLAY_SLOT_EVENT_TAG_REMOVED, kTag, 0, 0},
        {kObject, 2, AGES_GPLAY_SLOT_EVENT_TAG_ADDED, 112, 0, 0},
    };
    CHECK(lib.api->slots_post(lib.ctx, lib.world, events, 3) == AGES_OK);
    c = drain(lib);
    CHECK(find(c, AGES_GPLAY_CMD_HSM_EVENT, 500) && find(c, AGES_GPLAY_CMD_HSM_EVENT, 500)->payload == 77);
    CHECK(find(c, AGES_GPLAY_CMD_HSM_EVENT, 301) && find(c, AGES_GPLAY_CMD_SLOT_EVENT, 301));
    CHECK(find(c, AGES_GPLAY_CMD_HSM_EVENT, 302));
}

// A session behavior is in the registry, and a swap keeps both. GP-C-7.
void state_round_trip()
{
    const Bytes asset = interaction(AGES_GPLAY_INTERACTION_BEHAVIOR, {});
    Bytes blob;
    ages_gplay_world world;
    ages_gplay_session s;
    {
        Library old;
        old.create_world();
        CHECK(old.add(kInteraction, asset) == AGES_OK);
        s = begin(old);
        post(old, s, AGES_GPLAY_SESSION_EVENT_BEHAVIOR_STARTED);
        drain(old);
        const ages_writer writer = {&blob, write_fn};
        CHECK(old.desc->state_save(old.ctx, &writer) == AGES_OK);
        world = old.world;
    }
    Library next;
    CHECK(next.add(kInteraction, asset) == AGES_OK);
    CHECK(next.desc->state_load(next.ctx, blob.data(), blob.size()) == AGES_OK);
    next.world = world;
    ages_gplay_behavior_info list[2];
    uint32_t n = 0;
    CHECK(next.api->behaviors_list(next.ctx, next.world, kAgent, list, 2, &n) == AGES_OK);
    CHECK(n == 1 && list[0].def_id == kBehaviorDef && list[0].user == s.id);
    CHECK(next.api->behavior_stop(next.ctx, next.world, kAgent, 0) == AGES_OK);
    const Commands c = drain(next);
    CHECK(c.size() == 1 && c[0].session.id == s.id && c[0].payload == kBehaviorDef);
    post(next, s, AGES_GPLAY_SESSION_EVENT_BEHAVIOR_ENDED);
    CHECK(info(next, s).result == AGES_GPLAY_RESULT_SUCCEEDED);
    printf("AGES-PASS GP-C-7\n");
}

// Tasks that are active when the state is saved still watch and still undo.
void state_round_trip_with_tasks()
{
    const Bytes asset = interaction(
        AGES_GPLAY_INTERACTION_HSM,
        {task(1, AGES_GPLAY_ITASK_LISTEN_SLOT_EVENT, 0, 0),
         task(2, AGES_GPLAY_ITASK_MODIFY_SLOT_TAG, AGES_GPLAY_MODIFY_ON_ENTER_UNDO_ON_EXIT, kTag + 1)});
    Bytes blob;
    ages_gplay_world world;
    ages_gplay_session s;
    {
        Library old;
        old.create_world();
        CHECK(old.add(kInteraction, asset) == AGES_OK);
        s = begin(old);
        task_event(old, s, AGES_GPLAY_TASK_ENTER, 1);
        task_event(old, s, AGES_GPLAY_TASK_ENTER, 2);
        drain(old);
        const ages_writer writer = {&blob, write_fn};
        CHECK(old.desc->state_save(old.ctx, &writer) == AGES_OK);
        world = old.world;
    }
    Library next;
    CHECK(next.add(kInteraction, asset) == AGES_OK);
    CHECK(next.desc->state_load(next.ctx, blob.data(), blob.size()) == AGES_OK);
    next.world = world;
    CHECK(info(next, s).active_task_count == 2);
    const ages_gplay_slot_event sent = {kObject, 2, AGES_GPLAY_SLOT_EVENT_SENT, kSent, 0, 5};
    CHECK(next.api->slots_post(next.ctx, next.world, &sent, 1) == AGES_OK);
    Commands c = drain(next);
    CHECK(find(c, AGES_GPLAY_CMD_HSM_EVENT, kSent) && find(c, AGES_GPLAY_CMD_HSM_EVENT, kSent)->payload == 5);
    task_event(next, s, AGES_GPLAY_TASK_EXIT, 2, AGES_GPLAY_EXIT_SUCCEEDED);
    c = drain(next);
    CHECK(find(c, AGES_GPLAY_CMD_SLOT_TAG_REMOVE, kTag + 1));
    CHECK(info(next, s).active_task_count == 1);
}

}  // namespace

int main()
{
    behavior_session();
    machine_session();
    policies();
    undo();
    behaviors();
    watching_tasks();
    state_round_trip();
    state_round_trip_with_tasks();
    printf("interact tests passed\n");
    return 0;
}
