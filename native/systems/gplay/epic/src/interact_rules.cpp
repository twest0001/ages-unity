// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayInteractions/Source/GameplayInteractionsModule/Private/
//           AI/AITask_UseGameplayInteraction.cpp, StateTree/GameplayInteraction{ModifySlotTag,SendSlotEvent,
//           SetSlotEnabled,SyncSlotTagState,ListenSlotEvents,FindSlot}Task.cpp,
//           StateTree/GameplayInteractionSyncSlotTagTransition.cpp;
//           Engine/Plugins/Experimental/GameplayBehaviors/Source/GameplayBehaviorsModule/Private/
//           GameplayBehaviorSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// Interaction sessions as a command processor, and the behavior registry.
#include <string.h>

#include "ages/epic/ages_gplay_defs.h"
#include "src/interact_internal.hpp"

namespace ages {
namespace gplay {
namespace interact {
namespace {

constexpr uint32_t kExpandedTags = 64;

// Where the sync transition task is.
constexpr uint32_t kWaitFrom = 0, kWaitTo = 1, kDone = 2;

const ages_gplay_interaction_header& header(const Asset& a)
{
    return *reinterpret_cast<const ages_gplay_interaction_header*>(a.data());
}

const ages_gplay_interaction_task_def* task_defs(const Asset& a)
{
    return reinterpret_cast<const ages_gplay_interaction_task_def*>(a.data() + sizeof(ages_gplay_interaction_header));
}

// FGameplayTag::MatchesTag: `tag` is `wanted` or a child of it.
bool matches(ages_plugin_ctx& ctx, uint32_t tag, uint32_t wanted)
{
    if (tag == wanted) return true;
    uint32_t expanded[kExpandedTags];
    const uint32_t n = ctx.dictionary.expand(tags::Span{&tag, 1}, expanded, kExpandedTags);
    return tags::contains(tags::Span{expanded, n < kExpandedTags ? n : kExpandedTags}, wanted);
}

bool container_has(ages_plugin_ctx& ctx, const ages_tag_set& set, uint32_t wanted)
{
    for (uint32_t i = 0; i < set.count && i < 7u; ++i)
        if (matches(ctx, set.ids[i], wanted)) return true;
    return false;
}

// The mirrored slot, added enabled and untagged if new; null when full.
ages_gplay_slot_snapshot* mirror_of(Session& s, uint32_t slot)
{
    for (uint32_t i = 0; i < s.mirror_count; ++i)
        if (s.mirror[i].slot == slot) return &s.mirror[i];
    if (s.mirror_count >= AGES_GPLAY_MAX_SESSION_SLOTS) return nullptr;
    ages_gplay_slot_snapshot& m = s.mirror[s.mirror_count++];
    memset(&m, 0, sizeof(m));
    m.slot = slot;
    m.enabled = 1;
    return &m;
}

bool has_exact(const ages_tag_set& set, uint32_t tag)
{
    for (uint32_t i = 0; i < set.count && i < 7u; ++i)
        if (set.ids[i] == tag) return true;
    return false;
}

void add_tag(ages_tag_set& set, uint32_t tag)
{
    if (!has_exact(set, tag) && set.count < 7u) set.ids[set.count++] = tag;
}

void remove_tag(ages_tag_set& set, uint32_t tag)
{
    for (uint32_t i = 0; i < set.count && i < 7u; ++i)
        if (set.ids[i] == tag) {
            set.ids[i] = set.ids[--set.count];
            return;
        }
}

// The slot a task acts on: the session's, or the one a FIND_SLOT task found.
bool target_slot(const Session& s, const ages_gplay_interaction_task_def& d, uint32_t* out)
{
    if (!d.target_find_kind) {
        *out = s.slot;
        return true;
    }
    for (uint32_t i = 0; i < header(*s.interaction).task_count; ++i)
        if (task_defs(*s.interaction)[i].task_kind == d.target_find_kind && s.tasks[i].found) {
            *out = s.tasks[i].found - 1u;
            return true;
        }
    return false;
}

// FGameplayInteractionFindSlotTask::UpdateResult over the AGOD mirror.
bool find_slot(ages_plugin_ctx& ctx, const Session& s, const ages_gplay_interaction_task_def& d, uint32_t reference,
               uint32_t* out)
{
    if (!s.object_def) return false;
    const uint8_t* data = s.object_def->data();
    const ages_gplay_object_header& h = *reinterpret_cast<const ages_gplay_object_header*>(data);
    const auto* slots = reinterpret_cast<const ages_gplay_object_slot_def*>(data + sizeof(h));
    const auto* links = reinterpret_cast<const ages_gplay_slot_link_def*>(slots + h.slot_count);
    if (d.reference == AGES_GPLAY_SLOT_BY_LINK_TAG) {
        if (reference >= h.slot_count) return false;
        const ages_gplay_object_slot_def& from = slots[reference];
        for (uint32_t i = 0; i < from.link_count; ++i) {
            const ages_gplay_slot_link_def& link = links[from.link_begin + i];
            if (matches(ctx, link.tag, d.tag)) {
                *out = link.slot;
                return true;
            }
        }
        return false;
    }
    for (uint32_t i = 0; i < h.slot_count; ++i)
        if (container_has(ctx, slots[i].activity_tags, d.tag)) {
            *out = i;
            return true;
        }
    return false;
}

void slot_command(ages_plugin_ctx& ctx, World& world, const Session& s, ages_gplay_session id, uint32_t kind,
                  uint32_t slot, uint32_t tag, uint32_t value)
{
    ages_gplay_cmd c = command_of(s, id, kind);
    c.slot = slot;
    c.tag = tag;
    c.value = value;
    emit(ctx, world, c);
}

void modify_tag(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, uint32_t slot, uint32_t tag,
                bool add)
{
    if (ages_gplay_slot_snapshot* m = mirror_of(s, slot)) {
        if (add) add_tag(m->tags, tag);
        else remove_tag(m->tags, tag);
    }
    slot_command(ctx, world, s, id, add ? AGES_GPLAY_CMD_SLOT_TAG_ADD : AGES_GPLAY_CMD_SLOT_TAG_REMOVE, slot, tag, 0);
}

void set_enabled(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, uint32_t slot, uint32_t enabled)
{
    if (ages_gplay_slot_snapshot* m = mirror_of(s, slot)) m->enabled = enabled;
    slot_command(ctx, world, s, id, AGES_GPLAY_CMD_SLOT_SET_ENABLED, slot, 0, enabled);
}

// The break or transition event of a sync task: to the state machine, the slot, or both.
void sync_event(ages_plugin_ctx& ctx, World& world, const Session& s, ages_gplay_session id, uint32_t slot,
                uint32_t event, bool to_machine, bool to_slot)
{
    if (to_slot) slot_command(ctx, world, s, id, AGES_GPLAY_CMD_SLOT_EVENT, slot, event, 0);
    if (to_machine) slot_command(ctx, world, s, id, AGES_GPLAY_CMD_HSM_EVENT, slot, event, 0);
}

bool enter_task(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, uint32_t i)
{
    const ages_gplay_interaction_task_def& d = task_defs(*s.interaction)[i];
    TaskState& t = s.tasks[i];
    uint32_t slot = 0;
    if (!target_slot(s, d, &slot)) return false;
    const bool on_enter = d.policy == AGES_GPLAY_MODIFY_ON_ENTER || d.policy == AGES_GPLAY_MODIFY_ON_ENTER_UNDO_ON_EXIT;
    ages_gplay_slot_snapshot* m = mirror_of(s, slot);
    if (!m) return false;
    switch (d.type) {
    case AGES_GPLAY_ITASK_MODIFY_SLOT_TAG:
        if (on_enter) {
            const bool add = d.tag_op == AGES_GPLAY_TAG_OP_ADD;
            if (!add) t.flag = has_exact(m->tags, d.tag) ? 1u : 0u;  // bTagRemoved
            modify_tag(ctx, world, s, id, slot, d.tag, add);
        }
        break;
    case AGES_GPLAY_ITASK_SEND_SLOT_EVENT:
        if (d.policy == AGES_GPLAY_TRIGGER_ON_ENTER)
            slot_command(ctx, world, s, id, AGES_GPLAY_CMD_SLOT_EVENT, slot, d.tag, 0);
        break;
    case AGES_GPLAY_ITASK_SET_SLOT_ENABLED:
        if (on_enter) {
            t.flag = m->enabled;  // the state before
            set_enabled(ctx, world, s, id, slot, (d.flags & AGES_GPLAY_ITASKF_ENABLE) ? 1u : 0u);
        }
        break;
    case AGES_GPLAY_ITASK_SYNC_TAG_STATE:
        t.flag = 0;
        if (!container_has(ctx, m->tags, d.tag)) {
            sync_event(ctx, world, s, id, slot, d.event_id, true, true);
            t.flag = 1;  // break signalled
        }
        break;
    case AGES_GPLAY_ITASK_SYNC_TAG_TRANSITION:
        t.flag = kWaitFrom;
        if (container_has(ctx, m->tags, d.tag_to)) {
            sync_event(ctx, world, s, id, slot, d.event_id, true, false);
            t.flag = kDone;
        } else if (container_has(ctx, m->tags, d.tag)) {
            sync_event(ctx, world, s, id, slot, d.event_id, false, true);
            t.flag = kWaitTo;
        }
        break;
    case AGES_GPLAY_ITASK_FIND_SLOT: {
        uint32_t found = 0;
        if (!find_slot(ctx, s, d, slot, &found)) return false;
        t.found = found + 1u;
        ages_gplay_cmd c = command_of(s, id, AGES_GPLAY_CMD_HSM_PARAM);
        c.value = d.out_param;
        c.payload = found;
        emit(ctx, world, c);
        break;
    }
    default: break;  // LISTEN_SLOT_EVENT only watches
    }
    return true;
}

void exit_task(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, uint32_t i, bool failed,
               bool stopped)
{
    const ages_gplay_interaction_task_def& d = task_defs(*s.interaction)[i];
    TaskState& t = s.tasks[i];
    t.active = 0;
    uint32_t slot = 0;
    if (!target_slot(s, d, &slot)) return;
    const bool last_failed = failed || ((d.flags & AGES_GPLAY_ITASKF_EXTERNAL_STOP_IS_FAILURE) && stopped);
    const bool on_exit = d.policy == AGES_GPLAY_MODIFY_ON_EXIT
        || (last_failed && d.policy == AGES_GPLAY_MODIFY_ON_EXIT_FAILED)
        || (!last_failed && d.policy == AGES_GPLAY_MODIFY_ON_EXIT_SUCCEEDED);
    const bool undo = d.policy == AGES_GPLAY_MODIFY_ON_ENTER_UNDO_ON_EXIT;
    switch (d.type) {
    case AGES_GPLAY_ITASK_MODIFY_SLOT_TAG: {
        const bool add = d.tag_op == AGES_GPLAY_TAG_OP_ADD;
        if (undo) {
            if (add) modify_tag(ctx, world, s, id, slot, d.tag, false);
            else if (t.flag) modify_tag(ctx, world, s, id, slot, d.tag, true);
        } else if (on_exit) {
            modify_tag(ctx, world, s, id, slot, d.tag, add);
        }
        break;
    }
    case AGES_GPLAY_ITASK_SEND_SLOT_EVENT:
        if (d.policy == AGES_GPLAY_TRIGGER_ON_EXIT
            || (last_failed && d.policy == AGES_GPLAY_TRIGGER_ON_EXIT_FAILED)
            || (!last_failed && d.policy == AGES_GPLAY_TRIGGER_ON_EXIT_SUCCEEDED))
            slot_command(ctx, world, s, id, AGES_GPLAY_CMD_SLOT_EVENT, slot, d.tag, 0);
        break;
    case AGES_GPLAY_ITASK_SET_SLOT_ENABLED:
        if (undo) set_enabled(ctx, world, s, id, slot, t.flag);
        else if (on_exit)
            set_enabled(ctx, world, s, id, slot, (d.flags & AGES_GPLAY_ITASKF_ENABLE) ? 1u : 0u);
        break;
    case AGES_GPLAY_ITASK_SYNC_TAG_STATE:
        if (!t.flag) sync_event(ctx, world, s, id, slot, d.event_id, true, true);
        t.flag = 1;
        break;
    default: break;
    }
}

// Ends a running session: tasks out (newest first), behavior or state machine
// stopped, claim released unless it no longer exists.
void end(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, uint32_t result, uint32_t abort_reason,
         bool behavior_done)
{
    const bool aborted = result == AGES_GPLAY_RESULT_ABORTED;
    for (;;) {
        uint32_t newest = kMaxInteractionTasks;
        for (uint32_t i = 0; i < kMaxInteractionTasks; ++i)
            if (s.tasks[i].active && (newest == kMaxInteractionTasks || s.tasks[i].order > s.tasks[newest].order))
                newest = i;
        if (newest == kMaxInteractionTasks) break;
        exit_task(ctx, world, s, id, newest, result == AGES_GPLAY_RESULT_FAILED, aborted);
    }
    if (s.behavior) {
        remove_behavior(*world.interact, s.behavior);
        s.behavior = 0;
    }
    const bool is_machine = (header(*s.interaction).flags & AGES_GPLAY_INTERACTION_HSM) != 0;
    if (!behavior_done && (s.phase == AGES_GPLAY_PHASE_STARTING || s.phase == AGES_GPLAY_PHASE_RUNNING)) {
        ages_gplay_cmd c = command_of(s, id, is_machine ? AGES_GPLAY_CMD_HSM_STOP : AGES_GPLAY_CMD_BEHAVIOR_END);
        if (!is_machine) {
            c.value = 1;  // interrupted
            c.payload = header(*s.interaction).behavior_def_id;
        }
        emit(ctx, world, c);
    }
    if (abort_reason != AGES_GPLAY_ABORT_INTERNAL)
        emit(ctx, world, command_of(s, id, AGES_GPLAY_CMD_SOBJ_RELEASE));
    s.phase = AGES_GPLAY_PHASE_ENDED;
    s.result = result;
    s.abort_reason = abort_reason;
    ages_gplay_cmd c = command_of(s, id, AGES_GPLAY_CMD_SESSION_ENDED);
    c.value = result;
    c.tag = abort_reason;
    emit(ctx, world, c);
}

// UAITask_UseGameplayInteraction::StartInteraction.
void start(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id)
{
    const ages_gplay_interaction_header& h = header(*s.interaction);
    emit(ctx, world, command_of(s, id, AGES_GPLAY_CMD_SOBJ_USE));
    const bool is_machine = (h.flags & AGES_GPLAY_INTERACTION_HSM) != 0;
    ages_gplay_cmd c = command_of(s, id, is_machine ? AGES_GPLAY_CMD_HSM_START : AGES_GPLAY_CMD_BEHAVIOR_TRIGGER);
    c.payload = is_machine ? h.hsm_asset_id : h.behavior_def_id;
    s.phase = is_machine ? AGES_GPLAY_PHASE_RUNNING : AGES_GPLAY_PHASE_STARTING;
    emit(ctx, world, c);
}

}  // namespace

ages_result check_asset(const uint8_t* blob, uint64_t size)
{
    uint32_t magic;
    if (size < 24) return AGES_ERR_CORRUPT_DATA;
    memcpy(&magic, blob, 4);
    if (magic == AGES_GPLAY_INTERACTION_MAGIC) {
        ages_gplay_interaction_header h;
        if (size < sizeof(h)) return AGES_ERR_CORRUPT_DATA;
        memcpy(&h, blob, sizeof(h));
        if (h.version != AGES_GPLAY_ASSET_VERSION || h.total_size != size || h.task_count > kMaxInteractionTasks
            || (h.flags != AGES_GPLAY_INTERACTION_BEHAVIOR && h.flags != AGES_GPLAY_INTERACTION_HSM)
            || size != sizeof(h) + uint64_t(h.task_count) * sizeof(ages_gplay_interaction_task_def))
            return AGES_ERR_CORRUPT_DATA;
        uint32_t kinds[kMaxInteractionTasks];
        for (uint32_t i = 0; i < h.task_count; ++i) {
            ages_gplay_interaction_task_def d;
            memcpy(&d, blob + sizeof(h) + uint64_t(i) * sizeof(d), sizeof(d));
            const uint32_t policies = d.type == AGES_GPLAY_ITASK_SEND_SLOT_EVENT ? 4u : 5u;
            if (!d.task_kind || d.type < AGES_GPLAY_ITASK_MODIFY_SLOT_TAG || d.type > AGES_GPLAY_ITASK_FIND_SLOT
                || d.policy >= policies || d.tag_op > AGES_GPLAY_TAG_OP_REMOVE
                || d.reference > AGES_GPLAY_SLOT_BY_LINK_TAG)
                return AGES_ERR_CORRUPT_DATA;
            for (uint32_t k = 0; k < i; ++k)
                if (kinds[k] == d.task_kind) return AGES_ERR_CORRUPT_DATA;
            kinds[i] = d.task_kind;
        }
        return AGES_OK;
    }
    ages_gplay_object_header h;
    memcpy(&h, blob, sizeof(h));
    if (h.magic != AGES_GPLAY_OBJECT_MAGIC || h.version != AGES_GPLAY_ASSET_VERSION || h.total_size != size
        || h.flags != 0 || h.slot_count > AGES_GPLAY_MAX_SESSION_SLOTS || h.link_count > (1u << 16)
        || size != sizeof(h) + uint64_t(h.slot_count) * sizeof(ages_gplay_object_slot_def)
                       + uint64_t(h.link_count) * sizeof(ages_gplay_slot_link_def))
        return AGES_ERR_CORRUPT_DATA;
    const uint8_t* at = blob + sizeof(h);
    for (uint32_t i = 0; i < h.slot_count; ++i) {
        ages_gplay_object_slot_def s;
        memcpy(&s, at + uint64_t(i) * sizeof(s), sizeof(s));
        if (s.activity_tags.count > 7u || uint64_t(s.link_begin) + s.link_count > h.link_count)
            return AGES_ERR_CORRUPT_DATA;
    }
    at += uint64_t(h.slot_count) * sizeof(ages_gplay_object_slot_def);
    for (uint32_t i = 0; i < h.link_count; ++i) {
        ages_gplay_slot_link_def l;
        memcpy(&l, at + uint64_t(i) * sizeof(l), sizeof(l));
        if (l.slot >= h.slot_count) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

void emit(ages_plugin_ctx& ctx, World& world, const ages_gplay_cmd& command)
{
    if (!push_command(world, command)) ctx.host.logf(AGES_LOG_ERROR, "gplay", "out of memory: a command was lost");
}

ages_gplay_cmd command_of(const Session& s, ages_gplay_session id, uint32_t kind)
{
    ages_gplay_cmd c = {};
    c.session = id;
    c.kind = kind;
    c.slot = s.slot;
    c.object = s.object;
    c.agent = s.agent;
    c.claim = s.claim;
    return c;
}

void begin(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id)
{
    if (s.flags & AGES_GPLAY_SESSION_MOVE_TO) {
        s.phase = AGES_GPLAY_PHASE_MOVING;
        emit(ctx, world, command_of(s, id, AGES_GPLAY_CMD_MOVE_TO));
    } else {
        start(ctx, world, s, id);
    }
}

ages_result post_event(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, uint32_t event)
{
    if (s.phase == AGES_GPLAY_PHASE_ENDED) return AGES_ERR_STATE;
    const bool moving = s.phase == AGES_GPLAY_PHASE_MOVING;
    const bool starting = s.phase == AGES_GPLAY_PHASE_STARTING;
    const bool running = s.phase == AGES_GPLAY_PHASE_RUNNING;
    const bool is_machine = (header(*s.interaction).flags & AGES_GPLAY_INTERACTION_HSM) != 0;
    switch (event) {
    case AGES_GPLAY_SESSION_EVENT_MOVE_SUCCEEDED:
        if (!moving) return AGES_ERR_STATE;
        start(ctx, world, s, id);
        return AGES_OK;
    case AGES_GPLAY_SESSION_EVENT_MOVE_FAILED:
        if (!moving) return AGES_ERR_STATE;
        end(ctx, world, s, id, AGES_GPLAY_RESULT_FAILED, AGES_GPLAY_ABORT_UNSET, true);
        return AGES_OK;
    case AGES_GPLAY_SESSION_EVENT_USE_FAILED:
    case AGES_GPLAY_SESSION_EVENT_BEHAVIOR_REFUSED:
        if (moving) return AGES_ERR_STATE;
        end(ctx, world, s, id, AGES_GPLAY_RESULT_FAILED, AGES_GPLAY_ABORT_UNSET, true);
        return AGES_OK;
    case AGES_GPLAY_SESSION_EVENT_BEHAVIOR_STARTED:
        if (!starting) return AGES_ERR_STATE;
        s.phase = AGES_GPLAY_PHASE_RUNNING;
        s.behavior = add_behavior(*world.interact, s.agent, header(*s.interaction).behavior_def_id, id.id, id.id);
        return s.behavior ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    case AGES_GPLAY_SESSION_EVENT_BEHAVIOR_ENDED:
        if (is_machine || (!starting && !running)) return AGES_ERR_STATE;
        // One that ends during its own trigger makes the session fail.
        end(ctx, world, s, id, starting ? AGES_GPLAY_RESULT_FAILED : AGES_GPLAY_RESULT_SUCCEEDED,
            AGES_GPLAY_ABORT_UNSET, true);
        return AGES_OK;
    case AGES_GPLAY_SESSION_EVENT_HSM_SUCCEEDED:
    case AGES_GPLAY_SESSION_EVENT_HSM_FAILED:
        if (!is_machine || !running) return AGES_ERR_STATE;
        end(ctx, world, s, id,
            event == AGES_GPLAY_SESSION_EVENT_HSM_SUCCEEDED ? AGES_GPLAY_RESULT_SUCCEEDED : AGES_GPLAY_RESULT_FAILED,
            AGES_GPLAY_ABORT_UNSET, true);
        return AGES_OK;
    case AGES_GPLAY_SESSION_EVENT_ABORT:
        end(ctx, world, s, id, AGES_GPLAY_RESULT_ABORTED, AGES_GPLAY_ABORT_EXTERNAL, false);
        return AGES_OK;
    case AGES_GPLAY_SESSION_EVENT_INVALIDATED:
        end(ctx, world, s, id, AGES_GPLAY_RESULT_ABORTED, AGES_GPLAY_ABORT_INTERNAL, false);
        return AGES_OK;
    default: return AGES_ERR_INVALID_ARG;
    }
}

ages_result post_task(ages_plugin_ctx& ctx, World& world, Session& s, const ages_gplay_task_event& event)
{
    if (s.phase != AGES_GPLAY_PHASE_RUNNING) return AGES_ERR_STATE;
    const uint32_t count = header(*s.interaction).task_count;
    uint32_t i = 0;
    while (i < count && task_defs(*s.interaction)[i].task_kind != event.task_kind) ++i;
    if (i == count) return AGES_ERR_NOT_FOUND;
    TaskState& t = s.tasks[i];
    if (event.kind == AGES_GPLAY_TASK_ENTER) {
        if (t.active) return AGES_ERR_STATE;
        t.task_index = event.task_index;
        t.activation = event.activation;
        t.order = ++s.next_order;
        t.active = 1;
        if (!enter_task(ctx, world, s, event.session, i)) {
            t.active = 0;
            ages_gplay_cmd c = command_of(s, event.session, AGES_GPLAY_CMD_HSM_TASK_RESULT);
            c.task_index = event.task_index;
            c.activation = event.activation;
            c.value = 2;  // failed
            emit(ctx, world, c);
        }
        return AGES_OK;
    }
    if (event.kind != AGES_GPLAY_TASK_EXIT) return AGES_ERR_INVALID_ARG;
    if (!t.active) return AGES_ERR_STATE;
    exit_task(ctx, world, s, event.session, i, event.exit_status == AGES_GPLAY_EXIT_FAILED, false);
    return AGES_OK;
}

void post_slot(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, const ages_gplay_slot_event& e)
{
    ages_gplay_slot_snapshot* m = mirror_of(s, e.slot);
    if (!m) return;
    switch (e.kind) {
    case AGES_GPLAY_SLOT_EVENT_TAG_ADDED: add_tag(m->tags, e.tag); break;
    case AGES_GPLAY_SLOT_EVENT_TAG_REMOVED: remove_tag(m->tags, e.tag); break;
    case AGES_GPLAY_SLOT_EVENT_ENABLED: m->enabled = 1; break;
    case AGES_GPLAY_SLOT_EVENT_DISABLED: m->enabled = 0; break;
    default: break;
    }
    for (uint32_t i = 0; i < header(*s.interaction).task_count; ++i) {
        const ages_gplay_interaction_task_def& d = task_defs(*s.interaction)[i];
        TaskState& t = s.tasks[i];
        uint32_t slot = 0;
        if (!t.active || !target_slot(s, d, &slot) || slot != e.slot) continue;
        if (d.type == AGES_GPLAY_ITASK_LISTEN_SLOT_EVENT && e.kind == AGES_GPLAY_SLOT_EVENT_SENT) {
            ages_gplay_cmd c = command_of(s, id, AGES_GPLAY_CMD_HSM_EVENT);
            c.slot = slot;
            c.tag = e.tag;
            c.payload = e.payload;
            emit(ctx, world, c);
        } else if (d.type == AGES_GPLAY_ITASK_SYNC_TAG_STATE && e.kind == AGES_GPLAY_SLOT_EVENT_TAG_REMOVED) {
            if (!t.flag && matches(ctx, e.tag, d.tag)) {
                sync_event(ctx, world, s, id, slot, d.event_id, true, true);
                t.flag = 1;
            }
        } else if (d.type == AGES_GPLAY_ITASK_SYNC_TAG_TRANSITION && e.kind == AGES_GPLAY_SLOT_EVENT_TAG_ADDED) {
            if (t.flag == kWaitFrom && matches(ctx, e.tag, d.tag)) {
                sync_event(ctx, world, s, id, slot, d.event_id, false, true);
                t.flag = kWaitTo;
            } else if (t.flag == kWaitTo && matches(ctx, e.tag, d.tag_to)) {
                sync_event(ctx, world, s, id, slot, d.event_id, true, false);
                t.flag = kDone;
            }
        }
    }
}

uint64_t add_behavior(InteractWorld& w, uint64_t agent, uint64_t def_id, uint64_t user, uint64_t session)
{
    const uint64_t id = w.behavior_pool.alloc();
    if (id == AGES_NULL_ID) return 0;
    if (!w.behaviors.push(Behavior{id, agent, def_id, user, session})) {
        w.behavior_pool.free(id);
        return 0;
    }
    return id;
}

bool remove_behavior(InteractWorld& w, uint64_t id)
{
    if (!w.behavior_pool.valid(id)) return false;
    uint32_t at = 0;
    while (at < w.behaviors.size() && w.behaviors[at].id != id) ++at;
    if (at == w.behaviors.size()) return false;
    // RemoveAtSwap within this agent's own list: its last entry takes the place.
    uint32_t last = at;
    for (uint32_t i = at + 1u; i < w.behaviors.size(); ++i)
        if (w.behaviors[i].agent == w.behaviors[at].agent) last = i;
    if (last != at) w.behaviors[at] = w.behaviors[last];
    w.behaviors.remove_at(last);  // keeps the order of everyone else
    w.behavior_pool.free(id);
    return true;
}

// UGameplayBehaviorSubsystem::StopBehavior: from the end of the agent's list.
void stop_behaviors(ages_plugin_ctx& ctx, World& world, uint64_t agent, uint64_t def_id)
{
    InteractWorld& w = *world.interact;
    for (uint32_t i = w.behaviors.size(); i > 0; --i) {
        if (i > w.behaviors.size()) continue;
        const Behavior b = w.behaviors[i - 1u];
        if (b.agent != agent || (def_id && b.def_id != def_id)) continue;
        ages_gplay_cmd c = {};
        c.kind = AGES_GPLAY_CMD_BEHAVIOR_END;
        c.agent = agent;
        c.value = 1;  // interrupted
        c.payload = b.id;
        if (b.session && w.session_pool.valid(b.session)) {
            Session& s = w.sessions[HandlePool::index(b.session)];
            c = command_of(s, ages_gplay_session{b.session}, AGES_GPLAY_CMD_BEHAVIOR_END);
            c.value = 1;
            c.payload = b.def_id;
            s.behavior = 0;
        }
        emit(ctx, world, c);
        remove_behavior(w, b.id);
    }
}

}  // namespace interact
}  // namespace gplay
}  // namespace ages
