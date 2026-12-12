// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/CommonConversation/Source/CommonConversationRuntime/Private/ConversationInstance.cpp
//           .../CommonConversationRuntime/Private/ConversationTaskNode.cpp
//           .../CommonConversationRuntime/Private/ConversationLinkNode.cpp
//           .../CommonConversationRuntime/Private/ConversationRequirementNode.cpp
//           .../CommonConversationRuntime/Private/ConversationRegistry.cpp (entry point lookup)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The walk through a conversation graph, on flat validated assets. Changes from
// the original are listed in docs/systems/dialog/DESIGN.md section 2.1; the
// largest is that host code never runs inside the walk: it stops and writes
// commands instead.

#include <string.h>

#include "src/dialog_internal.hpp"

namespace ages {
namespace dialog {
namespace {

constexpr const char* kSystem = "dialog";

// Nodes one collection of branches may visit: links that lead back into each
// other would otherwise multiply at every level up to the depth limit.
constexpr uint32_t kMaxVisits = 4096;

enum class Next { Enter, Stop }; // Enter: inst->current changed, run it

struct NodeAt {
    const Asset* asset;
    const ages_dialog_node_def* node;
    explicit operator bool() const { return node != nullptr; }
};

NodeAt resolve(const World& world, const NodeRef& ref)
{
    const Asset* a = find_asset(world, ref.asset_id);
    return { a, a ? find_node(a->view, ref.node_id) : nullptr };
}

uint32_t var_bits(const Instance& inst, const AssetView& view, uint32_t index)
{
    const int32_t slot = var_slot(inst, view, index);
    return slot < 0 ? 0u : inst.vars[slot];
}

float as_float(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

uint32_t as_bits(float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof(bits));
    return bits;
}

template <class T>
bool compare(int32_t op, T a, T b)
{
    switch (op) {
    case AGES_DIALOG_OP_LT: return a < b;
    case AGES_DIALOG_OP_LE: return a <= b;
    case AGES_DIALOG_OP_EQ: return a == b;
    case AGES_DIALOG_OP_NE: return a != b;
    case AGES_DIALOG_OP_GE: return a >= b;
    default: return a > b;
    }
}

// The worst result of the node's requirements.
int32_t check_requirements(const Instance& inst, const AssetView& view, const ages_dialog_node_def& node)
{
    int32_t result = AGES_DIALOG_REQ_PASSED;
    for (uint32_t i = 0; i < node.requirement_count && result < AGES_DIALOG_REQ_FAILED_HIDDEN; ++i) {
        const ages_dialog_requirement_def& r = view.requirements[node.requirement_begin + i];
        const uint32_t bits = var_bits(inst, view, r.var);
        const bool passed = view.vars[r.var].type == AGES_DIALOG_TYPE_F32
            ? compare(r.op, as_float(bits), as_float(r.constant_bits))
            : compare(r.op, int32_t(bits), int32_t(r.constant_bits));
        if (!passed && r.on_fail > result) result = r.on_fail;
    }
    return result;
}

void apply_effects(Instance& inst, const AssetView& view, const ages_dialog_node_def& node)
{
    for (uint32_t i = 0; i < node.effect_count; ++i) {
        const ages_dialog_effect_def& e = view.effects[node.effect_begin + i];
        if (e.kind == AGES_DIALOG_EFFECT_HOST) continue;
        const int32_t slot = var_slot(inst, view, e.target);
        if (slot < 0) continue;
        if (e.kind == AGES_DIALOG_EFFECT_SET) inst.vars[slot] = e.bits;
        else if (view.vars[e.target].type == AGES_DIALOG_TYPE_F32)
            inst.vars[slot] = as_bits(as_float(inst.vars[slot]) + as_float(e.bits));
        else inst.vars[slot] += e.bits; // two's complement wrap
    }
}

bool needs_host(const AssetView& view, const ages_dialog_node_def& node)
{
    if (node.kind == AGES_DIALOG_NODE_ACTION) return true;
    for (uint32_t i = 0; i < node.effect_count; ++i)
        if (view.effects[node.effect_begin + i].kind == AGES_DIALOG_EFFECT_HOST) return true;
    return false;
}

int32_t default_result(int32_t kind)
{
    switch (kind) {
    case AGES_DIALOG_NODE_LINE: return AGES_DIALOG_RESULT_PAUSE;
    case AGES_DIALOG_NODE_RETURN_LAST: return AGES_DIALOG_RESULT_RETURN_LAST;
    case AGES_DIALOG_NODE_RETURN_CURRENT: return AGES_DIALOG_RESULT_RETURN_CURRENT;
    case AGES_DIALOG_NODE_RETURN_START: return AGES_DIALOG_RESULT_RETURN_START;
    case AGES_DIALOG_NODE_END: return AGES_DIALOG_RESULT_ABORT;
    default: return AGES_DIALOG_RESULT_ADVANCE;
    }
}

// ---- commands --------------------------------------------------------------

ages_dialog_cmd* push_cmd(Flow& f, int32_t kind)
{
    if (f.cmds.count >= f.cmds.capacity) return nullptr; // cannot happen within MAX_CMDS
    ages_dialog_cmd* c = &f.cmds.out[f.cmds.count++];
    memset(c, 0, sizeof(*c));
    c->inst = f.id;
    c->kind = kind;
    c->asset_id = f.inst->current.node.asset_id;
    c->node_id = f.inst->current.node.node_id;
    c->param = f.inst->current.param;
    c->serial = f.inst->serial;
    return c;
}

void new_serial(Instance& inst)
{
    if (++inst.serial == 0) inst.serial = 1;
}

Next end_flow(Flow& f, int32_t reason)
{
    Instance& inst = *f.inst;
    inst.status = AGES_DIALOG_STATUS_ENDED;
    inst.end_reason = reason;
    inst.branch_count = 0;
    inst.scope.count = 0;
    if (ages_dialog_cmd* c = push_cmd(f, AGES_DIALOG_CMD_ENDED)) c->end_reason = reason;
    return Next::Stop;
}

// ---- branches --------------------------------------------------------------

struct Collector {
    const World* world;
    const Instance* inst;
    Branch* out; // AGES_DIALOG_MAX_CHOICES entries
    uint32_t count;
    uint32_t visits;
    NodeRef returns[AGES_DIALOG_MAX_LINK_DEPTH];
};

void add_branch(Collector& c, const NodeRef& node, uint32_t choice_def, uint32_t param, int32_t result,
                uint32_t return_count)
{
    if (c.count >= AGES_DIALOG_MAX_CHOICES) {
        c.world->host.logf(AGES_LOG_WARN, kSystem, "more than %u branches; node %u dropped",
                           AGES_DIALOG_MAX_CHOICES, node.node_id);
        return;
    }
    Branch& b = c.out[c.count++];
    memset(&b, 0, sizeof(b));
    b.node = node;
    b.choice_def = choice_def;
    b.param = param;
    b.result = result;
    b.return_count = return_count;
    for (uint32_t i = 0; i < return_count; ++i)
        b.returns[i] = c.returns[i];
}

void collect(Collector& c, const Asset& asset, uint32_t node_index, uint32_t depth);

// Every entry point with this id, in every registered asset.
void collect_entry(Collector& c, uint32_t entry_id, uint32_t depth)
{
    for (uint32_t a = 0; a < c.world->assets.size() && c.count < AGES_DIALOG_MAX_CHOICES; ++a) {
        const Asset& asset = c.world->assets[a];
        for (uint32_t e = 0; e < asset.view.header->entry_count; ++e) {
            const ages_dialog_entry_def& entry = asset.view.entries[e];
            if (entry.entry_id != entry_id) continue;
            for (uint32_t i = 0; i < entry.link_count && c.visits < kMaxVisits; ++i)
                collect(c, asset, asset.view.links[entry.link_begin + i], depth);
        }
    }
}

// The branches that lead to one destination node. `depth` links have been
// followed to get here, and c.returns holds them.
void collect(Collector& c, const Asset& asset, uint32_t node_index, uint32_t depth)
{
    if (c.visits >= kMaxVisits) return;
    if (++c.visits == kMaxVisits)
        c.world->host.logf(AGES_LOG_WARN, kSystem, "links fan out too far; some choices are missing");
    const ages_dialog_node_def& node = asset.view.nodes[node_index];
    const NodeRef ref = { asset.asset_id, node.id, 0 };
    const int32_t result = check_requirements(*c.inst, asset.view, node);
    if (result >= AGES_DIALOG_REQ_FAILED_HIDDEN) return;

    if (node.kind == AGES_DIALOG_NODE_LINK) {
        const uint32_t before = c.count;
        if (depth < AGES_DIALOG_MAX_LINK_DEPTH) {
            c.returns[depth] = ref;
            collect_entry(c, node.link_entry_id, depth + 1);
        } else {
            c.world->host.logf(AGES_LOG_WARN, kSystem, "links nested deeper than %u at node %u",
                               AGES_DIALOG_MAX_LINK_DEPTH, node.id);
        }
        // Nothing to jump to: the link itself is a way forward.
        if (c.count == before && result == AGES_DIALOG_REQ_PASSED)
            add_branch(c, ref, AGES_DIALOG_NONE, 0, result, depth);
        return;
    }

    if (node.choice_count == 0) {
        if (result == AGES_DIALOG_REQ_PASSED) add_branch(c, ref, AGES_DIALOG_NONE, 0, result, depth);
        return;
    }
    for (uint32_t i = 0; i < node.choice_count; ++i) {
        const uint32_t def = node.choice_begin + i;
        const uint32_t repeat_var = asset.view.choices[def].repeat_var;
        uint32_t repeats = 1;
        if (repeat_var != AGES_DIALOG_NONE) {
            const int32_t n = int32_t(var_bits(*c.inst, asset.view, repeat_var));
            repeats = n <= 0 ? 0u : uint32_t(n) > AGES_DIALOG_MAX_REPEAT ? AGES_DIALOG_MAX_REPEAT : uint32_t(n);
        }
        for (uint32_t p = 0; p < repeats; ++p)
            add_branch(c, ref, def, p, result, depth);
    }
}

// The ways forward from the current node, into `out`.
uint32_t next_branches(const World& world, const Instance& inst, Branch* out)
{
    const NodeAt at = resolve(world, inst.current.node);
    if (!at) return 0;
    Collector c = {};
    c.world = &world;
    c.inst = &inst;
    c.out = out;
    for (uint32_t i = 0; i < at.node->link_count; ++i)
        collect(c, *at.asset, at.asset->view.links[at.node->link_begin + i], 0);
    return c.count;
}

// ---- moving ----------------------------------------------------------------

uint32_t random_below(Instance& inst, uint32_t n)
{
    Rng rng;
    memcpy(rng.s, inst.rng, sizeof(rng.s));
    const uint32_t value = rng.next_below(n);
    memcpy(inst.rng, rng.s, sizeof(rng.s));
    return value;
}

void push_scope(Flow& f, const NodeRef& ref)
{
    ScopeStack& s = f.inst->scope;
    if (s.count == AGES_DIALOG_MAX_SCOPE) {
        f.world->host.logf(AGES_LOG_WARN, kSystem, "more than %u nested sub-conversations; the outermost is forgotten",
                           AGES_DIALOG_MAX_SCOPE);
        memmove(s.items, s.items + 1, (AGES_DIALOG_MAX_SCOPE - 1) * sizeof(NodeRef));
        --s.count;
    }
    s.items[s.count++] = ref;
}

Next take(Flow& f, const Branch& branch)
{
    const Branch b = branch; // may point into inst->branches
    f.inst->current = b;
    for (uint32_t i = 0; i < b.return_count; ++i)
        push_scope(f, b.returns[i]);
    return Next::Enter;
}

bool still_valid(const Flow& f, const Branch& b)
{
    const NodeAt at = resolve(*f.world, b.node);
    if (!at) return false;
    if (at.node->flags & AGES_DIALOG_NODE_IGNORE_REQUIREMENTS_ON_ADVANCE) return true;
    return check_requirements(*f.inst, at.asset->view, *at.node) == AGES_DIALOG_REQ_PASSED;
}

// Leave the current node, by the branch the player picked or, with picked < 0,
// by one chosen here.
Next advance(Flow& f, int32_t picked)
{
    Instance& inst = *f.inst;
    if (picked < 0 && inst.branch_count == 0 && inst.scope.count > 0) {
        Branch back = {};
        back.node = inst.scope.items[inst.scope.count - 1];
        back.choice_def = AGES_DIALOG_NONE;
        inst.current = back;
        return Next::Enter;
    }

    uint8_t valid[AGES_DIALOG_MAX_CHOICES];
    uint32_t count = 0;
    for (uint32_t i = 0; i < inst.branch_count; ++i) {
        if (picked >= 0 ? i != uint32_t(picked) : inst.branches[i].result != AGES_DIALOG_REQ_PASSED) continue;
        if (still_valid(f, inst.branches[i])) valid[count++] = uint8_t(i);
    }
    if (count == 0) return end_flow(f, AGES_DIALOG_END_COMPLETE);

    // The order that applies is that of the node being left.
    const NodeAt from = resolve(*f.world, inst.current.node);
    const int32_t order = from ? from.node->branch_order : AGES_DIALOG_ORDER_RANDOM;
    const uint32_t index = order == AGES_DIALOG_ORDER_FIRST ? 0u
        : order == AGES_DIALOG_ORDER_LAST ? count - 1u : random_below(inst, count);
    return take(f, inst.branches[valid[index]]);
}

void push_checkpoint(Instance& inst)
{
    if (inst.checkpoint_count == AGES_DIALOG_MAX_CHECKPOINTS) {
        memmove(inst.checkpoints, inst.checkpoints + 1, (AGES_DIALOG_MAX_CHECKPOINTS - 1) * sizeof(Checkpoint));
        --inst.checkpoint_count;
    }
    Checkpoint& c = inst.checkpoints[inst.checkpoint_count++];
    c.branch = inst.current;
    c.scope = inst.scope;
}

Next return_to_current(Flow& f)
{
    Instance& inst = *f.inst;
    if (inst.checkpoint_count == 0) return end_flow(f, AGES_DIALOG_END_COMPLETE);
    // Pop: entering the node pauses again and pushes it back.
    const Checkpoint& c = inst.checkpoints[--inst.checkpoint_count];
    inst.scope = c.scope; // already includes the branch's returns
    inst.current = c.branch;
    return Next::Enter;
}

Next return_to_last(Flow& f)
{
    if (f.inst->checkpoint_count >= 2) --f.inst->checkpoint_count;
    return return_to_current(f);
}

Next return_to_start(Flow& f)
{
    Instance& inst = *f.inst;
    inst.scope.count = 0;
    inst.branch_count = 0;
    inst.checkpoint_count = 0;
    return take(f, inst.start);
}

// The current node has run with `type`; decide what happens next.
Next run_node(Flow& f, const NodeAt& at, int32_t type, const ages_dialog_result* result)
{
    Instance& inst = *f.inst;
    if (type != AGES_DIALOG_RESULT_ABORT) apply_effects(inst, at.asset->view, *at.node);

    // A link being returned to has now run.
    if (inst.scope.count > 0 && inst.scope.items[inst.scope.count - 1] == inst.current.node) --inst.scope.count;

    inst.branch_count = next_branches(*f.world, inst, inst.branches);

    switch (type) {
    case AGES_DIALOG_RESULT_ADVANCE:
        return advance(f, -1);
    case AGES_DIALOG_RESULT_ADVANCE_TO: {
        Branch to = {};
        to.node = { at.asset->asset_id, result->node_id, 0 };
        to.choice_def = AGES_DIALOG_NONE;
        inst.current = to;
        return Next::Enter;
    }
    case AGES_DIALOG_RESULT_PAUSE: {
        push_checkpoint(inst);
        new_serial(inst);
        inst.status = AGES_DIALOG_STATUS_WAITING_CHOICE;
        if (ages_dialog_cmd* c = push_cmd(f, AGES_DIALOG_CMD_LINE)) {
            c->speaker_id = result && result->speaker_id ? result->speaker_id : at.node->speaker_id;
            c->text_id = result && result->text_id ? result->text_id : at.node->text_id;
            c->data = at.node->user_data;
        }
        push_cmd(f, AGES_DIALOG_CMD_CHOICES);
        return Next::Stop;
    }
    case AGES_DIALOG_RESULT_RETURN_LAST:
        return return_to_last(f);
    case AGES_DIALOG_RESULT_RETURN_CURRENT:
        return return_to_current(f);
    case AGES_DIALOG_RESULT_RETURN_START:
        return return_to_start(f);
    default:
        return end_flow(f, AGES_DIALOG_END_ABORTED);
    }
}

Next enter_current(Flow& f)
{
    Instance& inst = *f.inst;
    const NodeAt at = resolve(*f.world, inst.current.node);
    if (!at) return end_flow(f, AGES_DIALOG_END_ASSET);
    if (++f.steps > AGES_DIALOG_MAX_STEPS) {
        f.world->host.logf(AGES_LOG_WARN, kSystem, "%u nodes without waiting; stopped at node %u",
                           AGES_DIALOG_MAX_STEPS, at.node->id);
        return end_flow(f, AGES_DIALOG_END_LOOP);
    }
    if (ages_dialog_cmd* c = push_cmd(f, AGES_DIALOG_CMD_NODE_ENTER)) c->data = at.node->user_data;

    if (needs_host(at.asset->view, *at.node)) {
        new_serial(inst);
        inst.status = AGES_DIALOG_STATUS_WAITING_HOST;
        if (at.node->kind == AGES_DIALOG_NODE_ACTION) {
            if (ages_dialog_cmd* c = push_cmd(f, AGES_DIALOG_CMD_EXEC)) {
                c->task_kind = at.node->task_kind;
                c->data = at.node->user_data;
            }
        }
        for (uint32_t i = 0; i < at.node->effect_count; ++i) {
            const ages_dialog_effect_def& e = at.asset->view.effects[at.node->effect_begin + i];
            if (e.kind != AGES_DIALOG_EFFECT_HOST) continue;
            if (ages_dialog_cmd* c = push_cmd(f, AGES_DIALOG_CMD_EFFECT)) {
                c->task_kind = e.target;
                c->data = e.bits;
            }
        }
        return Next::Stop;
    }
    return run_node(f, at, default_result(at.node->kind), nullptr);
}

void drive(Flow& f, Next next)
{
    while (next == Next::Enter)
        next = enter_current(f);
}

// The branch index behind offered choice `choice`, or -1.
int32_t offered_branch(const Instance& inst, uint32_t choice)
{
    for (uint32_t i = 0; i < inst.branch_count; ++i) {
        if (inst.branches[i].choice_def == AGES_DIALOG_NONE) continue;
        if (choice == 0) return int32_t(i);
        --choice;
    }
    return -1;
}

// With nothing the player can pick (no choices, or all unavailable) the offer
// ends with the implicit "continue".
bool needs_continue(const Instance& inst)
{
    for (uint32_t i = 0; i < inst.branch_count; ++i)
        if (inst.branches[i].choice_def != AGES_DIALOG_NONE && inst.branches[i].result == AGES_DIALOG_REQ_PASSED)
            return false;
    return true;
}

uint32_t offered_count(const Branch* branches, uint32_t count)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; ++i)
        n += branches[i].choice_def != AGES_DIALOG_NONE;
    return n;
}

bool same_offer(const Branch* a, uint32_t na, const Branch* b, uint32_t nb)
{
    if (offered_count(a, na) != offered_count(b, nb)) return false;
    uint32_t j = 0;
    for (uint32_t i = 0; i < na; ++i) {
        if (a[i].choice_def == AGES_DIALOG_NONE) continue;
        while (b[j].choice_def == AGES_DIALOG_NONE) ++j;
        const Branch& other = b[j++];
        if (!(a[i].node == other.node) || a[i].choice_def != other.choice_def || a[i].param != other.param
            || a[i].result != other.result)
            return false;
    }
    return true;
}

}  // namespace

void flow_start(Flow& f, uint32_t entry_id, uint32_t identifier_id)
{
    Instance& inst = *f.inst;
    inst.end_reason = AGES_DIALOG_END_NONE;
    inst.entry_id = entry_id;
    inst.scope.count = 0;
    inst.branch_count = 0;
    inst.checkpoint_count = 0;
    memset(&inst.current, 0, sizeof(inst.current));
    memset(&inst.start, 0, sizeof(inst.start));

    const Asset* asset = find_asset(*f.world, inst.asset_id);
    if (!asset) {
        end_flow(f, AGES_DIALOG_END_ASSET);
        return;
    }
    const AssetView& view = asset->view;
    const ages_dialog_entry_def* entry = nullptr;
    for (uint32_t i = 0; i < view.header->entry_count && !entry; ++i)
        if (view.entries[i].entry_id == entry_id && view.entries[i].identifier_id == identifier_id)
            entry = &view.entries[i];

    // A random one of the entry's destinations that is not hidden.
    const auto legal = [&](uint32_t link) {
        return check_requirements(inst, view, view.nodes[view.links[link]]) < AGES_DIALOG_REQ_FAILED_HIDDEN;
    };
    uint32_t count = 0;
    for (uint32_t i = 0; entry && i < entry->link_count; ++i)
        count += legal(entry->link_begin + i);
    if (count == 0) {
        end_flow(f, AGES_DIALOG_END_NO_ENTRY);
        return;
    }
    uint32_t pick = random_below(inst, count);
    uint32_t node_index = 0;
    for (uint32_t i = 0; i < entry->link_count; ++i) {
        if (!legal(entry->link_begin + i)) continue;
        if (pick-- == 0) {
            node_index = view.links[entry->link_begin + i];
            break;
        }
    }

    const ages_dialog_node_def& node = view.nodes[node_index];
    inst.start.node = { asset->asset_id, node.id, 0 };
    inst.start.choice_def = AGES_DIALOG_NONE;
    if (node.kind == AGES_DIALOG_NODE_LINK) { // an entry may jump straight elsewhere
        Collector c = {};
        c.world = f.world;
        c.inst = &inst;
        c.out = inst.branches;
        collect(c, *asset, node_index, 0);
        if (c.count > 0) inst.start = inst.branches[random_below(inst, c.count)];
    }
    drive(f, take(f, inst.start));
}

ages_result flow_choose(Flow& f, uint32_t choice_index)
{
    Instance& inst = *f.inst;
    int32_t picked = -1;
    if (!needs_continue(inst) || choice_index != offered_count(inst.branches, inst.branch_count)) {
        picked = offered_branch(inst, choice_index);
        if (picked < 0) return AGES_ERR_INVALID_ARG;
        if (inst.branches[picked].result != AGES_DIALOG_REQ_PASSED) return AGES_ERR_STATE;
    }
    drive(f, advance(f, picked));
    return AGES_OK;
}

ages_result flow_complete(Flow& f, const ages_dialog_result& result)
{
    const NodeAt at = resolve(*f.world, f.inst->current.node);
    if (!at) {
        end_flow(f, AGES_DIALOG_END_ASSET);
        return AGES_OK;
    }
    int32_t type = result.type;
    if (type < AGES_DIALOG_RESULT_DEFAULT || type > AGES_DIALOG_RESULT_ABORT) return AGES_ERR_INVALID_ARG;
    if (type != AGES_DIALOG_RESULT_DEFAULT && at.node->kind != AGES_DIALOG_NODE_ACTION) return AGES_ERR_INVALID_ARG;
    if (type == AGES_DIALOG_RESULT_ADVANCE_TO && !find_node(at.asset->view, result.node_id)) return AGES_ERR_NOT_FOUND;
    if (type == AGES_DIALOG_RESULT_DEFAULT) type = default_result(at.node->kind);
    drive(f, run_node(f, at, type, &result));
    return AGES_OK;
}

void flow_refresh(Flow& f)
{
    Instance& inst = *f.inst;
    if (!resolve(*f.world, inst.current.node)) {
        end_flow(f, AGES_DIALOG_END_ASSET);
        return;
    }
    Branch fresh[AGES_DIALOG_MAX_CHOICES];
    const uint32_t count = next_branches(*f.world, inst, fresh);
    const bool same = same_offer(inst.branches, inst.branch_count, fresh, count);
    if (count) memcpy(inst.branches, fresh, count * sizeof(Branch));
    inst.branch_count = count;
    if (same) return;
    new_serial(inst);
    push_cmd(f, AGES_DIALOG_CMD_CHOICES);
}

void flow_end(Flow& f, int32_t end_reason) { end_flow(f, end_reason); }

uint32_t flow_choices(const World& world, const Instance& inst, ages_dialog_choice* out, uint32_t capacity)
{
    if (inst.status != AGES_DIALOG_STATUS_WAITING_CHOICE) return 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < inst.branch_count; ++i) {
        const Branch& b = inst.branches[i];
        if (b.choice_def == AGES_DIALOG_NONE) continue;
        if (n < capacity) {
            ages_dialog_choice& c = out[n];
            memset(&c, 0, sizeof(c));
            c.asset_id = b.node.asset_id;
            c.node_id = b.node.node_id;
            c.choice_def = b.choice_def;
            c.param = b.param;
            c.available = b.result == AGES_DIALOG_REQ_PASSED;
            // The asset may have been replaced since the offer: bounds-check.
            const Asset* a = find_asset(world, b.node.asset_id);
            if (a && b.choice_def < a->view.header->choice_count) {
                const ages_dialog_choice_def& d = a->view.choices[b.choice_def];
                c.text_id = d.text_id;
                c.tag_id = d.tag_id;
                c.user_data = d.user_data;
            }
        }
        ++n;
    }
    if (needs_continue(inst)) {
        if (n < capacity) {
            ages_dialog_choice& c = out[n];
            memset(&c, 0, sizeof(c));
            c.choice_def = AGES_DIALOG_NONE;
            c.available = 1;
            c.flags = AGES_DIALOG_CHOICE_CONTINUE;
        }
        ++n;
    }
    return n;
}

}  // namespace dialog
}  // namespace ages
