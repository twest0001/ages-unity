// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "tags" tool plugin (ages_tags.h): dictionaries, queries and cue routes for
// hosts and editors. State = the loaded dictionary.
#include <string.h>

#include "ages/core/blob.hpp"
#include "ages/tags_iface.hpp"

using namespace ages;

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(Host h) : host(h), blob(h, AGES_MEM_ASSET) {}
    Host host;
    Array<uint8_t> blob;
    tags::Dictionary dict;
};

namespace {

constexpr uint32_t kStateTag = AGES_FOURCC('T', 'D', 'C', 'T');

bool tag_list(const uint32_t* ids, uint32_t count) { return count == 0 || ids != nullptr; }

// Sorted unique copy of a host tag list.
bool sorted_copy(const uint32_t* ids, uint32_t count, Array<uint32_t>& out)
{
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t lo = 0, hi = out.size();
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (out[mid] < ids[i]) lo = mid + 1;
            else hi = mid;
        }
        if (ids[i] == AGES_TAG_NONE || (lo < out.size() && out[lo] == ids[i])) continue;
        if (!out.insert(lo, ids[i])) return false;
    }
    return true;
}

bool expand(const tags::Dictionary& dict, const Array<uint32_t>& in, Array<uint32_t>& out)
{
    const tags::Span s = {in.data(), in.size()};
    if (!out.resize(in.size() * 8 + 8)) return false;
    uint32_t n = dict.expand(s, out.data(), out.size());
    if (n > out.size()) {
        if (!out.resize(n)) return false;
        n = dict.expand(s, out.data(), out.size());
    }
    return out.resize(n);
}

ages_result load_dictionary(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!blob || size > (1u << 28)) return AGES_ERR_INVALID_ARG;
    Array<uint8_t> copy(ctx->host, AGES_MEM_ASSET);
    if (!copy.resize(uint32_t(size))) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy.data(), blob, size_t(size));
    tags::Dictionary dict;
    const ages_result r = dict.load(copy.data(), size);
    if (r != AGES_OK) return r;
    ctx->blob.swap(copy);
    ctx->dict = dict;
    return AGES_OK;
}

ages_result AGES_CALL dict_build(ages_plugin_ctx* ctx, const ages_tag_source* tags_in, uint32_t count, uint32_t flags,
                                 const ages_writer* out)
{
    if (!ctx) return AGES_ERR_INVALID_HANDLE;
    tags::Log log = {ctx->host, "tags"};
    return tags::dictionary_build(tags_in, count, flags, out, log);
}

ages_result AGES_CALL dict_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    return ctx ? load_dictionary(ctx, blob, size) : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL dict_info(ages_plugin_ctx* ctx, uint32_t tag, ages_tag_info* out)
{
    if (!ctx || !out || out->size < sizeof(ages_tag_info)) return AGES_ERR_INVALID_ARG;
    ages_tag_info info = {};
    if (!ctx->dict.info(tag, &info)) return AGES_ERR_NOT_FOUND;
    info.size = sizeof info;
    info.version = AGES_TAG_INFO_VERSION;
    *out = info;
    return AGES_OK;
}

ages_result AGES_CALL dict_find(ages_plugin_ctx* ctx, const char* name, uint32_t* out)
{
    if (!ctx || !name || !out) return AGES_ERR_INVALID_ARG;
    const uint32_t id = ages_tag_id(name);
    if (!ctx->dict.contains(id)) return AGES_ERR_NOT_FOUND;
    *out = id;
    return AGES_OK;
}

ages_result AGES_CALL dict_summary(ages_plugin_ctx* ctx, uint32_t* out_count, uint32_t* out_hash)
{
    if (!ctx || !out_count || !out_hash) return AGES_ERR_INVALID_ARG;
    if (!ctx->dict.loaded()) return AGES_ERR_STATE;
    *out_count = ctx->dict.count();
    *out_hash = ctx->dict.hash();
    return AGES_OK;
}

ages_result AGES_CALL dict_children(ages_plugin_ctx* ctx, uint32_t tag, uint32_t* out, uint32_t capacity,
                                    uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    if (tag != AGES_TAG_NONE && !ctx->dict.contains(tag)) return AGES_ERR_NOT_FOUND;
    *out_count = ctx->dict.children(tag, out, capacity);
    return *out_count > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL net_index_of(ages_plugin_ctx* ctx, uint32_t tag, uint32_t* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    if (!ctx->dict.contains(tag)) return AGES_ERR_NOT_FOUND;
    *out = ctx->dict.net_index(tag);
    return AGES_OK;
}

ages_result AGES_CALL tag_of_net_index(ages_plugin_ctx* ctx, uint32_t net, uint32_t* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    if (net >= ctx->dict.count()) return AGES_ERR_NOT_FOUND;
    *out = ctx->dict.id_at_net(net);
    return AGES_OK;
}

ages_result AGES_CALL query_build(ages_plugin_ctx* ctx, const void* exprs, uint32_t expr_count, const uint32_t* ids,
                                  uint32_t id_count, const ages_writer* out)
{
    if (!ctx) return AGES_ERR_INVALID_HANDLE;
    return tags::query_build(exprs, expr_count, ids, id_count, ctx->host, out);
}

ages_result AGES_CALL query_eval(ages_plugin_ctx* ctx, const void* blob, uint64_t size, const uint32_t* ids,
                                 uint32_t count, int32_t* out)
{
    if (!ctx || !out || !tag_list(ids, count)) return AGES_ERR_INVALID_ARG;
    ages_result r = tags::query_validate(blob, size);
    if (r != AGES_OK) return r;
    Array<uint32_t> in(ctx->host, AGES_MEM_TEMP), all(ctx->host, AGES_MEM_TEMP);
    if (!sorted_copy(ids, count, in) || !expand(ctx->dict, in, all)) return AGES_ERR_OUT_OF_MEMORY;
    *out = tags::query_eval(blob, tags::Span{in.data(), in.size()}, tags::Span{all.data(), all.size()});
    return AGES_OK;
}

ages_result AGES_CALL query_describe(ages_plugin_ctx* ctx, const void* blob, uint64_t size, char* out,
                                     uint32_t capacity, uint32_t* out_len)
{
    if (!ctx || !out_len || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const ages_result r = tags::query_validate(blob, size);
    if (r != AGES_OK) return r;
    *out_len = tags::query_describe(blob, ctx->dict, out, capacity);
    return *out_len >= capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL query_tags(ages_plugin_ctx* ctx, const void* blob, uint64_t size, uint32_t* out,
                                 uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const ages_result r = tags::query_validate(blob, size);
    if (r != AGES_OK) return r;
    *out_count = tags::query_tags(blob, out, capacity);
    return *out_count > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL container_expand(ages_plugin_ctx* ctx, const uint32_t* ids, uint32_t count, uint32_t* out,
                                       uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out) || !tag_list(ids, count)) return AGES_ERR_INVALID_ARG;
    Array<uint32_t> in(ctx->host, AGES_MEM_TEMP), all(ctx->host, AGES_MEM_TEMP);
    if (!sorted_copy(ids, count, in) || !expand(ctx->dict, in, all)) return AGES_ERR_OUT_OF_MEMORY;
    // The contract orders the result by net index.
    for (uint32_t i = 1; i < all.size(); ++i) {
        const uint32_t v = all[i];
        uint32_t k = i;
        for (; k && ctx->dict.net_index(all[k - 1]) > ctx->dict.net_index(v); --k) all[k] = all[k - 1];
        all[k] = v;
    }
    *out_count = all.size();
    for (uint32_t i = 0; i < all.size() && i < capacity; ++i) out[i] = all[i];
    return all.size() > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL container_match(ages_plugin_ctx* ctx, const uint32_t* a, uint32_t a_count, const uint32_t* b,
                                      uint32_t b_count, int32_t mode, int32_t* out)
{
    if (!ctx || !out || !tag_list(a, a_count) || !tag_list(b, b_count) || mode < 0 || mode > AGES_TAGS_HAS_ALL_EXACT)
        return AGES_ERR_INVALID_ARG;
    Array<uint32_t> in(ctx->host, AGES_MEM_TEMP), all(ctx->host, AGES_MEM_TEMP), want(ctx->host, AGES_MEM_TEMP);
    if (!sorted_copy(a, a_count, in) || !sorted_copy(b, b_count, want) || !expand(ctx->dict, in, all))
        return AGES_ERR_OUT_OF_MEMORY;
    const tags::Span exact = {in.data(), in.size()}, expanded = {all.data(), all.size()},
                     wanted = {want.data(), want.size()};
    switch (mode) {
    case AGES_TAGS_HAS_ANY: *out = tags::has_any(expanded, wanted); break;
    case AGES_TAGS_HAS_ALL: *out = tags::has_all(expanded, wanted); break;
    case AGES_TAGS_HAS_ANY_EXACT: *out = tags::has_any_exact(exact, wanted); break;
    default: *out = tags::has_all_exact(exact, wanted); break;
    }
    return AGES_OK;
}

ages_result AGES_CALL cue_routes_build(ages_plugin_ctx* ctx, uint32_t root, const uint32_t* handlers, uint32_t count,
                                       const ages_writer* out)
{
    if (!ctx) return AGES_ERR_INVALID_HANDLE;
    return tags::cue_routes_build(ctx->dict, root, handlers, count, ctx->host, out);
}

ages_result AGES_CALL cue_route_find(ages_plugin_ctx* ctx, const void* blob, uint64_t size, uint32_t tag, int32_t* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const ages_result r = tags::cue_routes_validate(blob, size);
    if (r != AGES_OK) return r;
    *out = tags::cue_route_find(blob, size, tag);
    return AGES_OK;
}

const ages_tags_api kApi = {
    sizeof(ages_tags_api), AGES_TAGS_API_MINOR, dict_build, dict_load, dict_info, dict_find, dict_summary,
    dict_children, net_index_of, tag_of_net_index, query_build, query_eval, query_describe, query_tags,
    container_expand, container_match, cue_routes_build, cue_route_find,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(ages_host_api) || !host->mem_alloc || !host->mem_free || !host->log)
        return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>(Host(host));
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "tags", 1);
    w.begin_chunk(kStateTag, 1, AGES_CHUNK_REQUIRED);
    if (ctx->dict.loaded()) w.write(ctx->blob.data(), ctx->blob.size());
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx) return AGES_ERR_INVALID_HANDLE;
    BlobReader r;
    ages_result res = r.open(blob, size, "tags");
    if (res != AGES_OK) return res;
    if (r.schema() != 1) return AGES_ERR_VERSION;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag != kStateTag) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_VERSION;
            continue;
        }
        if (chunk.version != 1) return AGES_ERR_VERSION;
        if (!chunk.size) continue;
        if (chunk.size > (1u << 28)) return AGES_ERR_CORRUPT_DATA;
        Array<uint8_t> bytes(ctx->host, AGES_MEM_TEMP);
        res = r.read_array(&bytes, uint32_t(chunk.size));
        if (res == AGES_OK) res = load_dictionary(ctx, bytes.data(), bytes.size());
        if (res != AGES_OK) return res;
    }
    return AGES_OK;
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "tag_count")) *out = ctx->dict.count();
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "tags", "ages-tags " __DATE__, AGES_TAGS_API_MAJOR, AGES_TAGS_API_MINOR, 1, 1,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC, init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(tags) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
