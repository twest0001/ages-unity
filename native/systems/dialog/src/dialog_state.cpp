// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// State save/load: one chunk "DLGI" with the handle pool, then each live
// instance in slot order, field by field, only the used part of every array.
// Assets are not saved; the host registers them again before loading. The blob
// is untrusted.

#include <stdint.h>
#include <string.h>

#include "ages/core/core.hpp"

#include "src/dialog_internal.hpp"

namespace ages {
namespace dialog {
namespace {

constexpr uint32_t kChunkInstances = AGES_FOURCC('D', 'L', 'G', 'I');
constexpr uint32_t kChunkVersion = 1;

void put_ref(BlobWriter& w, const NodeRef& r)
{
    w.put(r.asset_id);
    w.put(r.node_id);
}

void put_branch(BlobWriter& w, const Branch& b)
{
    put_ref(w, b.node);
    w.put(b.choice_def);
    w.put(b.param);
    w.put(b.result);
    w.put(b.return_count);
    for (uint32_t i = 0; i < b.return_count; ++i)
        put_ref(w, b.returns[i]);
}

void put_scope(BlobWriter& w, const ScopeStack& s)
{
    w.put(s.count);
    for (uint32_t i = 0; i < s.count; ++i)
        put_ref(w, s.items[i]);
}

void put_instance(BlobWriter& w, const Instance& in)
{
    w.put(in.asset_id);
    w.put(in.user);
    w.put(in.status);
    w.put(in.end_reason);
    w.put(in.serial);
    w.put(in.entry_id);
    w.write(in.rng, sizeof(in.rng));
    w.put(in.branch_count);
    w.put(in.checkpoint_count);
    w.put(in.var_count);
    put_branch(w, in.current);
    put_branch(w, in.start);
    put_scope(w, in.scope);
    for (uint32_t i = 0; i < in.branch_count; ++i)
        put_branch(w, in.branches[i]);
    for (uint32_t i = 0; i < in.checkpoint_count; ++i) {
        put_branch(w, in.checkpoints[i].branch);
        put_scope(w, in.checkpoints[i].scope);
    }
    for (uint32_t i = 0; i < in.var_count; ++i) {
        w.put(in.var_names[i]);
        w.put(in.var_types[i]);
        w.put(in.vars[i]);
    }
}

bool get_ref(BlobReader& r, NodeRef* ref)
{
    return r.get(&ref->asset_id) >= 0 && r.get(&ref->node_id) >= 0;
}

bool get_branch(BlobReader& r, Branch* b)
{
    if (!get_ref(r, &b->node) || r.get(&b->choice_def) < 0 || r.get(&b->param) < 0 || r.get(&b->result) < 0
        || r.get(&b->return_count) < 0)
        return false;
    if ((b->choice_def != AGES_DIALOG_NONE && b->choice_def >= AGES_DIALOG_MAX_NODES)
        || b->param >= AGES_DIALOG_MAX_REPEAT || b->result < AGES_DIALOG_REQ_PASSED
        || b->result > AGES_DIALOG_REQ_FAILED_VISIBLE || b->return_count > AGES_DIALOG_MAX_LINK_DEPTH)
        return false;
    for (uint32_t i = 0; i < b->return_count; ++i)
        if (!get_ref(r, &b->returns[i])) return false;
    return true;
}

bool get_scope(BlobReader& r, ScopeStack* s)
{
    if (r.get(&s->count) < 0 || s->count > AGES_DIALOG_MAX_SCOPE) return false;
    for (uint32_t i = 0; i < s->count; ++i)
        if (!get_ref(r, &s->items[i])) return false;
    return true;
}

// `in` is zeroed.
bool get_instance(BlobReader& r, Instance& in)
{
    if (r.get(&in.asset_id) < 0 || r.get(&in.user) < 0 || r.get(&in.status) < 0 || r.get(&in.end_reason) < 0
        || r.get(&in.serial) < 0 || r.get(&in.entry_id) < 0 || r.read(in.rng, sizeof(in.rng)) < 0
        || r.get(&in.branch_count) < 0 || r.get(&in.checkpoint_count) < 0 || r.get(&in.var_count) < 0)
        return false;
    if (in.status < AGES_DIALOG_STATUS_IDLE || in.status > AGES_DIALOG_STATUS_ENDED
        || in.end_reason < AGES_DIALOG_END_NONE || in.end_reason > AGES_DIALOG_END_ASSET
        || (in.rng[0] | in.rng[1] | in.rng[2] | in.rng[3]) == 0 || in.branch_count > AGES_DIALOG_MAX_CHOICES
        || in.checkpoint_count > AGES_DIALOG_MAX_CHECKPOINTS || in.var_count > AGES_DIALOG_MAX_VARS)
        return false;
    if (!get_branch(r, &in.current) || !get_branch(r, &in.start) || !get_scope(r, &in.scope)) return false;
    for (uint32_t i = 0; i < in.branch_count; ++i)
        if (!get_branch(r, &in.branches[i])) return false;
    for (uint32_t i = 0; i < in.checkpoint_count; ++i)
        if (!get_branch(r, &in.checkpoints[i].branch) || !get_scope(r, &in.checkpoints[i].scope)) return false;
    for (uint32_t i = 0; i < in.var_count; ++i) {
        if (r.get(&in.var_names[i]) < 0 || r.get(&in.var_types[i]) < 0 || r.get(&in.vars[i]) < 0) return false;
        if (in.var_types[i] != AGES_DIALOG_TYPE_F32 && in.var_types[i] != AGES_DIALOG_TYPE_I32) return false;
    }
    return true;
}

ages_result load_instances(World& world, BlobReader& r)
{
    const ages_result res = world.instances.load(r);
    if (res < 0) return res;
    if (!world.slots.resize(world.instances.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < world.instances.size(); ++i) {
        Instance* inst = instance_alloc(world);
        if (!inst) return AGES_ERR_OUT_OF_MEMORY;
        world.slots[world.instances.index_at(i)] = inst; // owned now, even if reading fails
        if (!get_instance(r, *inst)) return AGES_ERR_CORRUPT_DATA;
    }
    return r.remaining() == 0 ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result world_state_save(const World& world, const ages_writer* out)
{
    BlobWriter w(world.host, "dialog", AGES_DIALOG_STATE_SCHEMA);
    w.begin_chunk(kChunkInstances, kChunkVersion, AGES_CHUNK_REQUIRED);
    world.instances.save(w);
    for (uint32_t i = 0; i < world.instances.size(); ++i)
        put_instance(w, *world.slots[world.instances.index_at(i)]);
    w.end_chunk();
    return w.finish(out);
}

ages_result world_state_load(World& world, const void* blob, uint64_t size)
{
    BlobReader r;
    ages_result res = r.open(blob, size, "dialog");
    if (res < 0) return res;
    if (r.schema() != AGES_DIALOG_STATE_SCHEMA) return AGES_ERR_VERSION;
    bool seen = false;
    ages_state_chunk chunk;
    while (res >= 0 && r.next_chunk(&chunk)) {
        if (chunk.tag == kChunkInstances && !seen) {
            seen = true;
            res = chunk.version == kChunkVersion ? load_instances(world, r) : AGES_ERR_VERSION;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            res = AGES_ERR_VERSION;
        }
    }
    if (res >= 0 && !seen) res = AGES_ERR_CORRUPT_DATA;
    if (res < 0) clear_instances(world); // leave the context valid and empty
    return res;
}

}  // namespace dialog
}  // namespace ages
