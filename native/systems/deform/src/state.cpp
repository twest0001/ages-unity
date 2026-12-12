// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// State blob: chunk INST = the instance id pool, then each live instance's
// persistent fields in id order. Programs and meshes are host assets: the host
// registers them again, under the same ids, before loading.

#include "src/internal/ages_deform_model.h"

namespace ages {
namespace deform {
namespace {

constexpr uint32_t kInstances = AGES_FOURCC('I', 'N', 'S', 'T');

template <class T>
void put_array(BlobWriter& w, const Array<T>& a)
{
    const uint32_t count = a.size();
    w.put(count);
    if (count) w.write(a.data(), uint64_t(count) * sizeof(T));
}

template <class T>
ages_result get_array(BlobReader& r, Array<T>& a)
{
    uint32_t count = 0;
    const ages_result head = r.get(&count);
    return head != AGES_OK ? head : r.read_array(&a, count);
}

#define AGES_TRY(call)                       \
    do {                                     \
        const ages_result r_ = (call);       \
        if (r_ != AGES_OK) return r_;        \
    } while (0)

ages_result load_instance(World& world, BlobReader& r, uint64_t id)
{
    uint64_t program_id = 0;
    uint64_t mesh_id = 0;
    AGES_TRY(r.get(&program_id));
    AGES_TRY(r.get(&mesh_id));
    ProgramEntry* program = find_program(world, program_id);
    Mesh* mesh = find_mesh(world, mesh_id);
    if (!program || !mesh) return AGES_ERR_CORRUPT_DATA;
    Instance* in = instance_allocate(world, *program, *mesh);
    if (!in) return AGES_ERR_OUT_OF_MEMORY;
    // Owned by the world from here on, so a failure below is cleaned up with it.
    world.instances[HandlePool::index(id)] = in;

    const uint32_t variables = in->variables.size();
    const uint32_t morphs = in->morph_weights.size();
    AGES_TRY(r.get(&in->layout));
    AGES_TRY(r.get(&in->has_layout));
    AGES_TRY(r.get(&in->needs_setup));
    AGES_TRY(r.get(&in->reset_version));
    AGES_TRY(r.get(&in->mesh_to_world));
    AGES_TRY(get_array(r, in->variables));
    AGES_TRY(get_array(r, in->morph_weights));
    if (in->variables.size() != variables || in->morph_weights.size() != morphs) return AGES_ERR_CORRUPT_DATA;
    AGES_TRY(r.get(&in->morph_version));
    AGES_TRY(get_array(r, in->triggers));

    uint32_t masks = 0;
    AGES_TRY(r.get(&masks));
    if (masks != in->mask_count) return AGES_ERR_CORRUPT_DATA;
    Array<uint16_t> bones(world.host, AGES_MEM_TEMP);
    const ages_deform_instance handle = {id};
    for (uint32_t i = 0; i < masks; ++i) {
        uint32_t name_id = 0;
        uint32_t version = 0;
        AGES_TRY(r.get(&name_id));
        AGES_TRY(r.get(&version));
        AGES_TRY(get_array(r, bones));
        if (name_id != in->masks[i].name_id) return AGES_ERR_CORRUPT_DATA;
        // Rebuilds the per-vertex weights from the mesh.
        if (bones.size()) AGES_TRY(rt_instance_set_mask(world, handle, name_id, bones.data(), bones.size()));
        in->masks[i].data_version = version;
    }
    return AGES_OK;
}

}  // namespace

ages_result world_save(const World& world, const ages_writer* out)
{
    BlobWriter w(world.host, "deform", AGES_DEFORM_STATE_SCHEMA);
    w.begin_chunk(kInstances, 1, AGES_CHUNK_REQUIRED);
    world.instance_ids.save(w);
    for (uint32_t i = 0; i < world.instance_ids.size(); ++i) {
        const Instance& in = *world.instances[world.instance_ids.index_at(i)];
        w.put(in.program_id);
        w.put(in.mesh_id);
        w.put(in.layout);
        w.put(in.has_layout);
        w.put(in.needs_setup);
        w.put(in.reset_version);
        w.put(in.mesh_to_world);
        put_array(w, in.variables);
        put_array(w, in.morph_weights);
        w.put(in.morph_version);
        put_array(w, in.triggers);
        w.put(in.mask_count);
        for (uint32_t m = 0; m < in.mask_count; ++m) {
            w.put(in.masks[m].name_id);
            w.put(in.masks[m].data_version);
            put_array(w, in.masks[m].bones);
        }
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result world_load(World& world, const void* blob, uint64_t size)
{
    if (world.instance_ids.size()) return AGES_ERR_STATE;
    BlobReader r;
    AGES_TRY(r.open(blob, size, "deform"));
    if (r.schema() != AGES_DEFORM_STATE_SCHEMA) return AGES_ERR_CORRUPT_DATA;
    ages_state_chunk chunk;
    ages_result result = AGES_ERR_CORRUPT_DATA;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag != kInstances) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) result = AGES_ERR_CORRUPT_DATA;
            continue;
        }
        result = world.instance_ids.load(r);
        if (result != AGES_OK) break;
        if (world.instance_ids.slot_count() > AGES_DEFORM_MAX_INSTANCES ||
            !world.instances.resize(world.instance_ids.slot_count())) {
            result = AGES_ERR_CORRUPT_DATA;
            break;
        }
        for (uint32_t i = 0; i < world.instance_ids.size() && result == AGES_OK; ++i)
            result = load_instance(world, r, world.instance_ids.id_at(i));
    }
    if (result != AGES_OK) {
        // Leave the context valid and empty of instances.
        for (uint32_t i = 0; i < world.instances.size(); ++i) {
            if (!world.instances[i]) continue;
            const ages_deform_instance handle = {world.instance_ids.id_of_index(i)};
            rt_instance_destroy(world, handle);
        }
        world.instance_ids.clear();
        world.instances.clear();
    }
    return result;
}

}  // namespace deform
}  // namespace ages
