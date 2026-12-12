// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages::TagTable: hierarchical tags. A tag id is any non-zero uint32 (usually
// ages_name_id of its name); parent_id 0 means no parent.
#ifndef AGES_CORE_TAG_TABLE_HPP
#define AGES_CORE_TAG_TABLE_HPP

#include "ages/core/blob.hpp"

namespace ages {

struct TagDef {
    uint32_t id;
    uint32_t parent_id;
};

class TagTable {
public:
    TagTable() = default;
    explicit TagTable(Host host) { init(host); }
    void init(Host host);
    void clear();

    // Add tags, all or nothing. A parent may be defined later in the same call (or
    // never: it then acts as a root). Repeating an identical definition is allowed.
    // AGES_ERR_INVALID_ARG: id 0, a different parent for a known id, or a cycle.
    ages_result define(const TagDef* defs, uint32_t count);

    // True when `query` is `tag` or one of its ancestors.
    bool matches(uint32_t tag, uint32_t query) const;
    bool contains(uint32_t id) const;
    uint32_t parent(uint32_t id) const;  // 0 if none or unknown

    uint32_t size() const { return defs_.size(); }
    TagDef at(uint32_t i) const { return defs_[i]; }  // sorted by id

    bool save(BlobWriter& w) const;    // into the current chunk
    ages_result load(BlobReader& r);   // replaces the contents; empty on failure

private:
    uint32_t lower_bound(const Array<TagDef>& defs, uint32_t id) const;
    bool acyclic(const Array<TagDef>& defs) const;
    Host host_;
    Array<TagDef> defs_;
};

}  // namespace ages

#endif
