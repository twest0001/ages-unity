// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GameplayTags/Private/GameplayTagContainer.cpp and
//           Classes/GameplayTagContainer.h (FGameplayTagQuery token stream, FQueryEvaluator)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include <stdio.h>
#include <string.h>

#include "epic/tags/tag_query.hpp"
#include "systems/tags/include/ages/tags_iface.hpp"

namespace ages {
namespace tags {

namespace {

struct Stream {
    const uint8_t* tokens;
    uint32_t count;
    uint32_t at;
    const uint8_t* tag_ids;
    uint32_t tag_count;
    bool bad;

    uint8_t next()
    {
        if (at < count) return tokens[at++];
        bad = true;
        return 0;
    }
    uint32_t tag(uint32_t i) const
    {
        uint32_t id;
        memcpy(&id, tag_ids + uint64_t(i) * 4u, 4);
        return id;
    }
};

bool open_stream(const void* blob, uint64_t size, Stream& s)
{
    ages_tagq_blob_header h;
    if (!blob || size < sizeof h) return false;
    memcpy(&h, blob, sizeof h);
    if (h.magic != AGES_TAGQ_MAGIC || h.version != AGES_TAGQ_VERSION) return false;
    const uint64_t padded = (uint64_t(h.token_count) + 3u) & ~uint64_t(3);
    if (h.tag_count > AGES_TAGQ_MAX_TAGS || h.total_size != size
        || sizeof h + padded + uint64_t(h.tag_count) * 4u != size)
        return false;
    const uint8_t* tokens = static_cast<const uint8_t*>(blob) + sizeof h;
    s = Stream{tokens, h.token_count, 0, tokens + padded, h.tag_count, false};
    return true;
}

bool is_tag_expr(int32_t type)
{
    return type == AGES_TAGQ_ANY_TAGS_MATCH || type == AGES_TAGQ_ALL_TAGS_MATCH || type == AGES_TAGQ_NO_TAGS_MATCH
        || type == AGES_TAGQ_ANY_TAGS_EXACT_MATCH || type == AGES_TAGQ_ALL_TAGS_EXACT_MATCH;
}
bool is_set_expr(int32_t type)
{
    return type == AGES_TAGQ_ANY_EXPR_MATCH || type == AGES_TAGQ_ALL_EXPR_MATCH || type == AGES_TAGQ_NO_EXPR_MATCH;
}

// Structure check of one expression, every tag index included.
bool walk(Stream& s, uint32_t depth)
{
    if (depth >= kMaxQueryDepth) return false;
    const int32_t type = s.next();
    const uint32_t n = s.next();
    if (s.bad || (!is_tag_expr(type) && !is_set_expr(type))) return false;
    for (uint32_t i = 0; i < n; ++i) {
        if (is_set_expr(type)) {
            if (!walk(s, depth + 1)) return false;
        } else {
            const uint32_t index = s.next();
            if (s.bad || index >= s.tag_count) return false;
        }
    }
    return true;
}

struct Text {
    char* out;
    uint32_t capacity;
    uint32_t length;
    void put(const char* s)
    {
        for (; *s; ++s, ++length)
            if (length + 1 < capacity) out[length] = *s;
    }
};

void describe(Stream& s, const Dictionary& dict, Text& text, uint32_t depth)
{
    const int32_t type = s.next();
    const uint32_t n = s.next();
    if (s.bad || depth >= kMaxQueryDepth) return;
    static const char* const kNames[] = {"?", "ANY", "ALL", "NONE", "ANY", "ALL", "NONE", "ANYEXACT", "ALLEXACT"};
    text.put(type > 0 && type <= 8 ? kNames[type] : "?");
    text.put(is_set_expr(type) ? "( " : "(");
    for (uint32_t i = 0; i < n && !s.bad; ++i) {
        if (i) text.put(", ");
        if (is_set_expr(type)) {
            describe(s, dict, text, depth + 1);
        } else {
            const uint32_t index = s.next();
            const uint32_t id = index < s.tag_count ? s.tag(index) : 0;
            ages_tag_info info = {};
            if (dict.info(id, &info) && info.name) {
                text.put(info.name);
            } else {
                char hex[12];
                snprintf(hex, sizeof hex, "#%08x", id);
                text.put(hex);
            }
        }
    }
    text.put(is_set_expr(type) ? " )" : ")");
}

struct Builder {
    const ages_tagq_expr* exprs;
    uint32_t expr_count;
    const uint32_t* ids;
    uint32_t id_count;
    Array<uint8_t> tokens;
    Array<uint32_t> dictionary;  // tags in first-use order
    ages_result error = AGES_OK;

    void emit(uint32_t token)
    {
        if (tokens.size() >= 65536u || !tokens.push(uint8_t(token))) error = AGES_ERR_INVALID_ARG;
    }
    void expr(uint32_t index, uint32_t depth)
    {
        const ages_tagq_expr& e = exprs[index];
        const bool set = is_set_expr(e.type);
        if (depth >= kMaxQueryDepth || (!set && !is_tag_expr(e.type)) || e.count > AGES_TAGQ_MAX_CHILDREN
            || uint64_t(e.first) + e.count > (set ? expr_count : id_count)) {
            error = AGES_ERR_INVALID_ARG;
            return;
        }
        emit(uint32_t(e.type));
        emit(e.count);
        for (uint32_t i = 0; i < e.count && error == AGES_OK; ++i) {
            if (set) {
                if (e.first + i <= index) error = AGES_ERR_INVALID_ARG;  // children come after parents
                else expr(e.first + i, depth + 1);
                continue;
            }
            const uint32_t id = ids[e.first + i];
            uint32_t at = 0;
            while (at < dictionary.size() && dictionary[at] != id) ++at;
            if (at == dictionary.size() && (at >= AGES_TAGQ_MAX_TAGS || !dictionary.push(id))) {
                error = AGES_ERR_INVALID_ARG;
                return;
            }
            emit(at);
        }
    }
};

}  // namespace

ages_result query_validate(const void* blob, uint64_t size)
{
    Stream s;
    if (!open_stream(blob, size, s)) return AGES_ERR_CORRUPT_DATA;
    if (s.next() != AGES_TAGQ_STREAM_VERSION || s.bad) return AGES_ERR_CORRUPT_DATA;
    const uint8_t has_root = s.next();
    if (s.bad || has_root > 1) return AGES_ERR_CORRUPT_DATA;
    if (has_root && !walk(s, 0)) return AGES_ERR_CORRUPT_DATA;
    return !s.bad && s.at == s.count ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

bool query_is_empty(const void* blob)
{
    const uint8_t* b = static_cast<const uint8_t*>(blob);
    return !b || b[sizeof(ages_tagq_blob_header) + 1] == 0;
}

bool query_eval(const void* blob, Span explicit_tags, Span expanded_tags)
{
    if (!blob) return false;
    ages_tagq_blob_header h;
    memcpy(&h, blob, sizeof h);
    const TagSet expanded = {expanded_tags.ids, expanded_tags.count, nullptr, 0};
    const TagSet exact = {explicit_tags.ids, explicit_tags.count, nullptr, 0};
    bool match = false;
    const auto same = [](uint32_t tag, uint32_t wanted) { return tag == wanted; };
    return evaluate_query(blob, h.total_size, expanded, exact, same, &match) == AGES_OK && match;
}

uint32_t query_tags(const void* blob, uint32_t* out, uint32_t capacity)
{
    if (!blob) return 0;
    ages_tagq_blob_header h;
    memcpy(&h, blob, sizeof h);
    Stream s;
    if (!open_stream(blob, h.total_size, s)) return 0;
    for (uint32_t i = 0; i < s.tag_count && i < capacity; ++i) out[i] = s.tag(i);
    return s.tag_count;
}

uint32_t query_describe(const void* blob, const Dictionary& dict, char* out, uint32_t capacity)
{
    Text text = {out, capacity, 0};
    ages_tagq_blob_header h;
    Stream s;
    if (blob) {
        memcpy(&h, blob, sizeof h);
        if (open_stream(blob, h.total_size, s)) {
            s.next();
            if (s.next()) describe(s, dict, text, 0);
        }
    }
    if (capacity) out[text.length < capacity ? text.length : capacity - 1] = 0;
    return text.length;
}

ages_result query_build(const void* exprs, uint32_t expr_count, const uint32_t* tag_ids, uint32_t tag_count,
                        Host host, const ages_writer* out)
{
    if ((expr_count && !exprs) || (tag_count && !tag_ids) || !out || !out->write || expr_count > 4096)
        return AGES_ERR_INVALID_ARG;
    Builder b = {static_cast<const ages_tagq_expr*>(exprs), expr_count, tag_ids, tag_count,
                 Array<uint8_t>(), Array<uint32_t>()};
    b.tokens.init(host, AGES_MEM_TEMP);
    b.dictionary.init(host, AGES_MEM_TEMP);
    b.emit(AGES_TAGQ_STREAM_VERSION);
    b.emit(expr_count ? 1u : 0u);
    if (expr_count) b.expr(0, 0);
    if (b.error != AGES_OK) return b.error;

    const uint32_t token_count = b.tokens.size();
    const uint32_t padded = (token_count + 3u) & ~3u;
    ages_tagq_blob_header h = {};
    h.magic = AGES_TAGQ_MAGIC;
    h.version = AGES_TAGQ_VERSION;
    h.token_count = token_count;
    h.tag_count = b.dictionary.size();
    h.total_size = uint32_t(sizeof h) + padded + h.tag_count * 4u;
    Array<uint8_t> blob(host, AGES_MEM_TEMP);
    if (!blob.resize(h.total_size)) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(blob.data(), &h, sizeof h);
    memcpy(blob.data() + sizeof h, b.tokens.data(), token_count);
    if (h.tag_count) memcpy(blob.data() + sizeof h + padded, b.dictionary.data(), size_t(h.tag_count) * 4u);
    return out->write(out->user, blob.data(), blob.size());
}

}  // namespace tags
}  // namespace ages
