// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The library context, assets, and the entries that forward to track B.
#include "context.hpp"

namespace ages {
namespace animgraph {
namespace {

constexpr uint32_t kMaxReferences = 1024;

bool is_media_kind(uint32_t magic)
{
    return magic == AGES_ASSET_BLEND_PROFILE || magic == AGES_ASSET_BLEND_SPACE ||
           magic == AGES_ASSET_MONTAGE;
}

bool graph_references(const GraphRuntime& g, ages_asset_id asset)
{
    if (g.skeleton == asset) return true;
    for (uint32_t i = 0; i < g.view.node_count; ++i)
        if (g.node_assets[i] == asset) return true;
    for (uint32_t i = 0; i < g.view.transition_count; ++i)
        if (g.transition_assets[i] == asset) return true;
    return false;
}

// Instances plus registered assets that use `asset`.
uint32_t asset_uses(const Context& c, ages_asset_id asset)
{
    uint32_t uses = instance_uses(c, asset);
    for (uint32_t i = 0; i < c.registry.count(); ++i) {
        const anim::Asset& a = c.registry.at(i);
        if (a.id == asset) continue;
        if (a.magic == AGES_ASSET_ANIM_GRAPH) {
            const GraphRuntime* g = graph_runtime(c, a.id);
            if (g && graph_references(*g, asset)) ++uses;
        } else if (is_media_kind(a.magic)) {
            ages_asset_id refs[kMaxReferences];
            const uint32_t n = asset_references(c.registry, a.id, refs, kMaxReferences);
            // More references than fit: assume the asset is among them.
            bool used = n > kMaxReferences;
            for (uint32_t k = 0; k < n && k < kMaxReferences && !used; ++k) used = refs[k] == asset;
            if (used) ++uses;
        }
    }
    return uses;
}

template <class T>
ages_result check_desc(const T* desc, uint32_t version, const ages_writer* out)
{
    if (!desc || !out || !out->write || desc->size < sizeof(T)) return AGES_ERR_INVALID_ARG;
    return desc->version == version ? AGES_OK : AGES_ERR_VERSION;
}

}  // namespace

Context* context_create(Host host)
{
    Context* c = host.create<Context>();
    if (!c) return nullptr;
    c->host = host;
    c->space = anim::Space(host.space());
    if (!c->space.valid())
        host.logf(AGES_LOG_WARN, AGES_ANIMGRAPH_SYSTEM_NAME, "invalid host space; assuming Z up, metres");
    c->registry.init(host);
    c->pool.init(host);
    c->instances.init(host);
    if (!c->registry.add_kind(AGES_ASSET_ANIM_GRAPH, AGES_ANIMGRAPH_BLOB_VERSION, graph_register_check, c) ||
        !add_asset_kinds(c->registry) || !c->scratch.init(host)) {
        host.destroy(c);
        return nullptr;
    }
    return c;
}

void context_destroy(Context* c)
{
    if (!c) return;
    const Host host = c->host;
    destroy_instances(*c);
    c->registry.clear();  // detaches the graph runtimes while the context is whole
    host.destroy(c);
}

ages_result asset_register(Context& c, ages_asset_id id, const void* blob, uint64_t size, uint32_t flags)
{
    const ages_result r = c.registry.add(id, blob, size, flags);
    if (r < 0) return r;
    const anim::Asset* a = c.registry.find(id);
    bool ready = a != nullptr;
    if (ready && a->magic == AGES_ASSET_ANIM_GRAPH)
        ready = graph_prepare(c, id);
    else if (ready && is_media_kind(a->magic))
        ready = prepare_asset(c.host, c.registry, id);
    if (!ready) {
        c.registry.remove(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result asset_unregister(Context& c, ages_asset_id id)
{
    if (!c.registry.find(id)) return AGES_ERR_NOT_FOUND;
    if (asset_uses(c, id)) return AGES_ERR_STATE;
    return c.registry.remove(id);
}

ages_result asset_info(Context& c, ages_asset_id id, ages_asset_info* out)
{
    const ages_result r = c.registry.info(id, out);
    if (r >= 0) out->ref_count = asset_uses(c, id);
    return r;
}

ages_result blend_profile_cook_entry(Context& c, ages_asset_id skeleton, const ages_blend_profile_desc* desc,
                                     const ages_writer* out)
{
    const ages_result r = check_desc(desc, AGES_BLEND_PROFILE_DESC_VERSION, out);
    return r < 0 ? r : blend_profile_cook(c.host, c.registry, skeleton, *desc, out);
}

ages_result blend_space_cook_entry(Context& c, ages_asset_id skeleton, const ages_blend_space_desc* desc,
                                   const ages_writer* out)
{
    const ages_result r = check_desc(desc, AGES_BLEND_SPACE_DESC_VERSION, out);
    return r < 0 ? r : blend_space_cook(c.host, c.registry, skeleton, *desc, out);
}

ages_result montage_cook_entry(Context& c, ages_asset_id skeleton, const ages_montage_desc* desc,
                               const ages_writer* out)
{
    const ages_result r = check_desc(desc, AGES_MONTAGE_DESC_VERSION, out);
    return r < 0 ? r : montage_cook(c.host, c.registry, skeleton, *desc, out);
}

ages_result blend_space_weights_entry(Context& c, ages_asset_id space, float x, float y,
                                      ages_blend_weight* out, uint32_t capacity, uint32_t* out_count)
{
    if (!out_count || (capacity && !out) || !__builtin_isfinite(x) || !__builtin_isfinite(y))
        return AGES_ERR_INVALID_ARG;
    const anim::Asset* a = c.registry.find(space);
    if (!a || a->magic != AGES_ASSET_BLEND_SPACE) return AGES_ERR_NOT_FOUND;
    *out_count = blend_space_weights(c.registry, space, x, y, out, capacity);
    return *out_count > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result montage_info_entry(Context& c, ages_asset_id montage, ages_montage_info* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    const anim::Asset* a = c.registry.find(montage);
    if (!a || a->magic != AGES_ASSET_MONTAGE) return AGES_ERR_NOT_FOUND;
    return montage_query(c.registry, montage, out);
}

}  // namespace animgraph
}  // namespace ages
