// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GameplayTags/Private/GameplayTagsManager.cpp (ConstructNetIndex ordering, parents);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayCueSet.cpp
//           (cue tag routing: nearest registered parent below the base cue tag)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include <string.h>

#include "epic/tags/include/ages/epic/ages_tags_defs.h"
#include "systems/tags/include/ages/tags_iface.hpp"

namespace ages {
namespace tags {

namespace {

template <class T>
T load_pod(const uint8_t* p)
{
    T v;
    memcpy(&v, p, sizeof v);
    return v;
}

ages_tagd_header header_of(const uint8_t* blob) { return load_pod<ages_tagd_header>(blob); }
ages_tagd_entry entry_of(const uint8_t* blob, uint32_t net)
{
    return load_pod<ages_tagd_entry>(blob + header_of(blob).entries_offset + uint64_t(net) * sizeof(ages_tagd_entry));
}
uint32_t u32_at(const uint8_t* p, uint32_t i) { return load_pod<uint32_t>(p + uint64_t(i) * 4u); }

bool section_ok(uint64_t offset, uint64_t count, uint64_t elem, uint64_t size)
{
    return (offset & 7u) == 0 && offset >= sizeof(ages_tagd_header) && offset <= size
        && count <= (size - offset) / elem;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }

}  // namespace

ages_result Dictionary::load(const void* blob, uint64_t size)
{
    blob_ = nullptr;
    const uint8_t* b = static_cast<const uint8_t*>(blob);
    if (!b || size < sizeof(ages_tagd_header)) return AGES_ERR_CORRUPT_DATA;
    const ages_tagd_header h = header_of(b);
    if (h.magic != AGES_TAGD_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_TAGD_VERSION) return AGES_ERR_VERSION;
    const uint32_t n = h.tag_count;
    if (h.total_size != size || n > (1u << 20) || h.common_count > n
        || !section_ok(h.entries_offset, n, sizeof(ages_tagd_entry), size)
        || !section_ok(h.lookup_offset, n, sizeof(ages_tagd_lookup), size)
        || !section_ok(h.children_offset, n, 4, size))
        return AGES_ERR_CORRUPT_DATA;
    const bool names = (h.flags & AGES_TAGD_HAS_NAMES) != 0;
    if (names && !section_ok(h.names_offset, h.name_pool_size, 1, size)) return AGES_ERR_CORRUPT_DATA;

    uint32_t previous = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const ages_tagd_lookup l =
            load_pod<ages_tagd_lookup>(b + h.lookup_offset + uint64_t(i) * sizeof(ages_tagd_lookup));
        if (l.id <= previous || l.net_index >= n) return AGES_ERR_CORRUPT_DATA;
        previous = l.id;
        const ages_tagd_entry e = load_pod<ages_tagd_entry>(b + h.entries_offset + uint64_t(l.net_index) * sizeof(e));
        if (e.id != l.id) return AGES_ERR_CORRUPT_DATA;
    }
    // lookup has n distinct ids that each match entries[net], so entries is a
    // bijection. Depth strictly falls along parents, which rules out cycles.
    for (uint32_t i = 0; i < n; ++i) {
        const ages_tagd_entry e = load_pod<ages_tagd_entry>(b + h.entries_offset + uint64_t(i) * sizeof(e));
        if (e.depth > 63) return AGES_ERR_CORRUPT_DATA;
        if (e.parent == AGES_TAGD_NO_PARENT) {
            if (e.depth != 0) return AGES_ERR_CORRUPT_DATA;
        } else {
            if (e.parent >= n) return AGES_ERR_CORRUPT_DATA;
            const ages_tagd_entry p =
                load_pod<ages_tagd_entry>(b + h.entries_offset + uint64_t(e.parent) * sizeof(p));
            if (p.depth + 1 != e.depth) return AGES_ERR_CORRUPT_DATA;
        }
        if (uint64_t(e.child_begin) + e.child_count > n) return AGES_ERR_CORRUPT_DATA;
        if (u32_at(b + h.children_offset, i) >= n) return AGES_ERR_CORRUPT_DATA;
        if (names) {
            if (uint64_t(e.name_offset) + e.name_len >= h.name_pool_size
                || b[h.names_offset + e.name_offset + e.name_len] != 0)
                return AGES_ERR_CORRUPT_DATA;
        }
    }
    blob_ = b;
    return AGES_OK;
}

uint32_t Dictionary::count() const { return blob_ ? header_of(blob_).tag_count : 0; }
uint32_t Dictionary::hash() const { return blob_ ? header_of(blob_).hash : 0; }

uint32_t Dictionary::find(uint32_t id) const
{
    if (!blob_) return UINT32_MAX;
    const ages_tagd_header h = header_of(blob_);
    uint32_t lo = 0, hi = h.tag_count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const ages_tagd_lookup l =
            load_pod<ages_tagd_lookup>(blob_ + h.lookup_offset + uint64_t(mid) * sizeof(ages_tagd_lookup));
        if (l.id == id) return l.net_index;
        if (l.id < id) lo = mid + 1;
        else hi = mid;
    }
    return UINT32_MAX;
}

bool Dictionary::contains(uint32_t id) const { return find(id) != UINT32_MAX; }

uint32_t Dictionary::parent(uint32_t id) const
{
    const uint32_t net = find(id);
    if (net == UINT32_MAX) return AGES_TAG_NONE;
    const uint32_t p = entry_of(blob_, net).parent;
    return p == AGES_TAGD_NO_PARENT ? AGES_TAG_NONE : entry_of(blob_, p).id;
}

uint32_t Dictionary::net_index(uint32_t id) const
{
    const uint32_t net = find(id);
    return net == UINT32_MAX ? count() + 1 : net;  // InvalidTagNetIndex
}

uint32_t Dictionary::id_at_net(uint32_t net) const { return net < count() ? entry_of(blob_, net).id : AGES_TAG_NONE; }

uint32_t Dictionary::expand(Span in, uint32_t* out, uint32_t capacity) const
{
    // Small sets: gather into a sorted local buffer, counting past capacity.
    uint32_t n = 0, dropped = 0;
    uint32_t local[256];
    uint32_t* dst = capacity > 256 ? out : local;
    const uint32_t max = capacity > 256 ? capacity : 256;
    for (uint32_t i = 0; i < in.count; ++i) {
        uint32_t guard = 0;
        for (uint32_t t = in.ids[i]; t != AGES_TAG_NONE && guard < 64; t = parent(t), ++guard) {
            uint32_t lo = 0, hi = n;
            while (lo < hi) {
                const uint32_t mid = lo + (hi - lo) / 2;
                if (dst[mid] < t) lo = mid + 1;
                else hi = mid;
            }
            if (lo < n && dst[lo] == t) break;  // its parents are present too
            if (n == max) {
                ++dropped;
                continue;
            }
            memmove(dst + lo + 1, dst + lo, size_t(n - lo) * 4u);
            dst[lo] = t;
            ++n;
        }
    }
    if (dst == local && out)
        memcpy(out, local, size_t(n < capacity ? n : capacity) * 4u);
    return n + dropped;
}

bool Dictionary::info(uint32_t id, ages_tag_info* out) const
{
    const uint32_t net = find(id);
    if (net == UINT32_MAX) return false;
    const ages_tagd_header h = header_of(blob_);
    const ages_tagd_entry e = entry_of(blob_, net);
    out->id = e.id;
    out->parent_id = e.parent == AGES_TAGD_NO_PARENT ? AGES_TAG_NONE : entry_of(blob_, e.parent).id;
    out->net_index = net;
    out->depth = e.depth;
    out->child_count = e.child_count;
    out->flags = e.flags;
    out->name = (h.flags & AGES_TAGD_HAS_NAMES)
        ? reinterpret_cast<const char*>(blob_ + h.names_offset + e.name_offset)
        : nullptr;
    return true;
}

uint32_t Dictionary::children(uint32_t id, uint32_t* out, uint32_t capacity) const
{
    if (!blob_) return 0;
    const ages_tagd_header h = header_of(blob_);
    uint32_t n = 0;
    if (id == AGES_TAG_NONE) {
        for (uint32_t i = 0; i < h.tag_count; ++i) {
            const ages_tagd_entry e = entry_of(blob_, i);
            if (e.parent != AGES_TAGD_NO_PARENT) continue;
            if (n < capacity) out[n] = e.id;
            ++n;
        }
        return n;
    }
    const uint32_t net = find(id);
    if (net == UINT32_MAX) return 0;
    const ages_tagd_entry e = entry_of(blob_, net);
    for (uint32_t i = 0; i < e.child_count; ++i) {
        if (n < capacity) out[n] = entry_of(blob_, u32_at(blob_ + h.children_offset, e.child_begin + i)).id;
        ++n;
    }
    return n;
}

namespace {

struct Node {
    uint32_t name;  // into the pool
    uint32_t len;
    uint32_t id;
    uint32_t flags;
};

int compare_names(const char* a, uint32_t an, const char* b, uint32_t bn)
{
    const uint32_t n = an < bn ? an : bn;
    for (uint32_t i = 0; i < n; ++i) {
        const unsigned char x = static_cast<unsigned char>(lower(a[i]));
        const unsigned char y = static_cast<unsigned char>(lower(b[i]));
        if (x != y) return x < y ? -1 : 1;
    }
    return an == bn ? 0 : (an < bn ? -1 : 1);
}

bool valid_name(const char* s, uint32_t len)
{
    if (!len || len > 255 || s[0] == '.' || s[len - 1] == '.') return false;
    for (uint32_t i = 0; i < len; ++i) {
        const char c = s[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'
            || c == '-' || c == '.';
        if (!ok || (c == '.' && s[i + 1] == '.')) return false;
    }
    return true;
}

}  // namespace

ages_result dictionary_build(const ages_tag_source* tags, uint32_t n, uint32_t flags, const ages_writer* out, Log& log)
{
    if ((n && !tags) || !out || !out->write || n > (1u << 18)) return AGES_ERR_INVALID_ARG;
    Array<char> pool(log.host, AGES_MEM_TEMP);
    Array<Node> nodes(log.host, AGES_MEM_TEMP);  // sorted by lower-case name

    for (uint32_t i = 0; i < n; ++i) {
        const char* name = tags[i].name;
        if (!name) return AGES_ERR_INVALID_ARG;
        uint32_t len = 0;
        while (len < 256 && name[len]) ++len;
        if (!valid_name(name, len)) {
            log.host.logf(AGES_LOG_ERROR, log.system, "invalid tag name '%.64s'", name);
            return AGES_ERR_INVALID_ARG;
        }
        // Every prefix ending before a '.' is an implicit parent.
        for (uint32_t end = 1; end <= len; ++end) {
            if (end != len && name[end] != '.') continue;
            uint32_t lo = 0, hi = nodes.size();
            while (lo < hi) {
                const uint32_t mid = lo + (hi - lo) / 2;
                if (compare_names(pool.data() + nodes[mid].name, nodes[mid].len, name, end) < 0) lo = mid + 1;
                else hi = mid;
            }
            const bool found =
                lo < nodes.size() && compare_names(pool.data() + nodes[lo].name, nodes[lo].len, name, end) == 0;
            if (!found) {
                Node node = {pool.size(), end, 0, 0};
                uint32_t h = 2166136261u;
                for (uint32_t k = 0; k < end; ++k) {
                    h ^= static_cast<uint8_t>(lower(name[k]));
                    h *= 16777619u;
                }
                node.id = h;
                if (!pool.append(name, end) || !pool.push(0) || !nodes.insert(lo, node)) return AGES_ERR_OUT_OF_MEMORY;
            }
            if (end == len) nodes[lo].flags |= tags[i].flags;
        }
    }
    const uint32_t count = nodes.size();

    // CommonlyReplicatedTags are swapped to the front, in sorted order.
    Array<Node> order(log.host, AGES_MEM_TEMP);
    Array<uint32_t> position(log.host, AGES_MEM_TEMP);  // sorted index -> net index
    Array<uint32_t> at(log.host, AGES_MEM_TEMP);        // net index -> sorted index
    if (!order.resize(count) || !position.resize(count) || !at.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) position[i] = at[i] = i;
    uint32_t common = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!(nodes[i].flags & AGES_TAG_COMMON_REPLICATED)) continue;
        const uint32_t from = position[i];
        const uint32_t other = at[common];
        at[common] = i;
        at[from] = other;
        position[i] = common;
        position[other] = from;
        ++common;
    }
    for (uint32_t i = 0; i < count; ++i) order[i] = nodes[at[i]];

    // Id table sorted by id; equal neighbours are a hash collision.
    Array<ages_tagd_lookup> lookup(log.host, AGES_MEM_TEMP);
    if (!lookup.reserve(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t id = order[i].id;
        uint32_t lo = 0, hi = lookup.size();
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (lookup[mid].id < id) lo = mid + 1;
            else hi = mid;
        }
        if (id == 0 || (lo < lookup.size() && lookup[lo].id == id)) {
            log.host.logf(AGES_LOG_ERROR, log.system, "tag id collision on '%s'", pool.data() + order[i].name);
            return AGES_ERR_STATE;
        }
        if (!lookup.insert(lo, ages_tagd_lookup{id, i})) return AGES_ERR_OUT_OF_MEMORY;
    }

    Array<ages_tagd_entry> entries(log.host, AGES_MEM_TEMP);
    Array<uint32_t> children(log.host, AGES_MEM_TEMP);
    if (!entries.resize(count) || !children.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t max_depth = 0;
    const bool keep = (flags & AGES_TAGS_BUILD_KEEP_NAMES) != 0;
    uint32_t name_pool = 0;
    for (uint32_t i = 0; i < count; ++i) {
        ages_tagd_entry& e = entries[i];
        const Node& node = order[i];
        const char* name = pool.data() + node.name;
        e.id = node.id;
        e.flags = node.flags;
        e.parent = AGES_TAGD_NO_PARENT;
        uint32_t last_dot = 0;
        for (uint32_t k = 0; k < node.len; ++k)
            if (name[k] == '.') {
                last_dot = k;
                ++e.depth;
            }
        if (last_dot) {
            uint32_t lo = 0, hi = count;
            while (lo < hi) {
                const uint32_t mid = lo + (hi - lo) / 2;
                if (compare_names(pool.data() + nodes[mid].name, nodes[mid].len, name, last_dot) < 0) lo = mid + 1;
                else hi = mid;
            }
            e.parent = position[lo];
        }
        if (e.depth > max_depth) max_depth = e.depth;
        if (keep) {
            e.name_offset = name_pool;
            e.name_len = node.len;
            name_pool += node.len + 1;
        }
    }
    uint32_t child_at = 0;
    for (uint32_t i = 0; i < count; ++i) {
        entries[i].child_begin = child_at;
        for (uint32_t k = 0; k < count; ++k)
            if (entries[k].parent == i) children[child_at++] = k;
        entries[i].child_count = child_at - entries[i].child_begin;
    }

    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < count; ++i) {
        const char* name = pool.data() + order[i].name;
        for (uint32_t k = 0; k <= order[i].len; ++k) {
            hash ^= static_cast<uint8_t>(k < order[i].len ? lower(name[k]) : 0);
            hash *= 16777619u;
        }
    }

    auto pad = [](uint64_t v) { return (v + 7u) & ~uint64_t(7); };
    ages_tagd_header h = {};
    h.magic = AGES_TAGD_MAGIC;
    h.version = AGES_TAGD_VERSION;
    h.tag_count = count;
    h.common_count = common;
    h.hash = hash;
    h.flags = keep ? AGES_TAGD_HAS_NAMES : 0;
    h.max_depth = max_depth;
    h.name_pool_size = name_pool;
    h.entries_offset = sizeof h;
    h.lookup_offset = pad(h.entries_offset + uint64_t(count) * sizeof(ages_tagd_entry));
    h.children_offset = pad(h.lookup_offset + uint64_t(count) * sizeof(ages_tagd_lookup));
    const uint64_t names_at = pad(h.children_offset + uint64_t(count) * 4u);
    h.names_offset = keep ? names_at : 0;
    h.total_size = pad(names_at + name_pool);

    Array<uint8_t> blob(log.host, AGES_MEM_TEMP);
    if (!blob.resize(uint32_t(h.total_size))) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(blob.data(), &h, sizeof h);
    if (count) {
        memcpy(blob.data() + h.entries_offset, entries.data(), count * sizeof(ages_tagd_entry));
        memcpy(blob.data() + h.lookup_offset, lookup.data(), count * sizeof(ages_tagd_lookup));
        memcpy(blob.data() + h.children_offset, children.data(), size_t(count) * 4u);
    }
    if (keep)
        for (uint32_t i = 0; i < count; ++i)
            memcpy(blob.data() + names_at + entries[i].name_offset, pool.data() + order[i].name, order[i].len);
    return out->write(out->user, blob.data(), blob.size());
}

ages_result cue_routes_build(const Dictionary& dict, uint32_t root, const uint32_t* handler_tags, uint32_t n,
                             Host host, const ages_writer* out)
{
    if ((n && !handler_tags) || !out || !out->write || !dict.contains(root)) return AGES_ERR_INVALID_ARG;
    Array<ages_cue_route> routes(host, AGES_MEM_TEMP);
    for (uint32_t net = 0; net < dict.count(); ++net) {
        const uint32_t tag = dict.id_at_net(net);
        bool under = false;
        for (uint32_t t = tag; t != AGES_TAG_NONE; t = dict.parent(t))
            if (t == root) {
                under = true;
                break;
            }
        if (!under) continue;
        // Own handler, else the nearest parent's, stopping before the root tag.
        int32_t handler = -1;
        for (uint32_t t = tag; t != AGES_TAG_NONE && handler < 0; t = dict.parent(t)) {
            if (t == root && t != tag) break;
            for (uint32_t i = 0; i < n; ++i)
                if (handler_tags[i] == t) {
                    handler = int32_t(i);
                    break;
                }
        }
        uint32_t lo = 0, hi = routes.size();
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (routes[mid].tag_id < tag) lo = mid + 1;
            else hi = mid;
        }
        if (!routes.insert(lo, ages_cue_route{tag, handler})) return AGES_ERR_OUT_OF_MEMORY;
    }
    ages_cuer_header h = {};
    h.magic = AGES_CUER_MAGIC;
    h.version = AGES_CUER_VERSION;
    h.root_tag = root;
    h.count = routes.size();
    h.handler_count = n;
    h.dict_hash = dict.hash();
    Array<uint8_t> blob(host, AGES_MEM_TEMP);
    if (!blob.resize(uint32_t(sizeof h + uint64_t(h.count) * sizeof(ages_cue_route)))) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(blob.data(), &h, sizeof h);
    if (h.count) memcpy(blob.data() + sizeof h, routes.data(), size_t(h.count) * sizeof(ages_cue_route));
    return out->write(out->user, blob.data(), blob.size());
}

ages_result cue_routes_validate(const void* blob, uint64_t size)
{
    if (!blob || size < sizeof(ages_cuer_header)) return AGES_ERR_CORRUPT_DATA;
    const uint8_t* b = static_cast<const uint8_t*>(blob);
    const ages_cuer_header h = load_pod<ages_cuer_header>(b);
    if (h.magic != AGES_CUER_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_CUER_VERSION) return AGES_ERR_VERSION;
    if (sizeof h + uint64_t(h.count) * sizeof(ages_cue_route) != size) return AGES_ERR_CORRUPT_DATA;
    uint32_t previous = 0;
    for (uint32_t i = 0; i < h.count; ++i) {
        const ages_cue_route r = load_pod<ages_cue_route>(b + sizeof h + uint64_t(i) * sizeof(r));
        if (r.tag_id <= previous || r.handler < -1 || (r.handler >= 0 && uint32_t(r.handler) >= h.handler_count))
            return AGES_ERR_CORRUPT_DATA;
        previous = r.tag_id;
    }
    return AGES_OK;
}

int32_t cue_route_find(const void* blob, uint64_t size, uint32_t tag)
{
    if (!blob || size < sizeof(ages_cuer_header)) return -1;
    const uint8_t* b = static_cast<const uint8_t*>(blob);
    const ages_cuer_header h = load_pod<ages_cuer_header>(b);
    if (sizeof h + uint64_t(h.count) * sizeof(ages_cue_route) > size) return -1;
    uint32_t lo = 0, hi = h.count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const ages_cue_route r = load_pod<ages_cue_route>(b + sizeof h + uint64_t(mid) * sizeof(r));
        if (r.tag_id == tag) return r.handler;
        if (r.tag_id < tag) lo = mid + 1;
        else hi = mid;
    }
    return -1;
}

}  // namespace tags
}  // namespace ages
