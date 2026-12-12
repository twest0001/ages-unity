// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The validated copy of a catalog blob and the lookups on it.
#ifndef AGES_UIFLOW_CATALOG_HPP
#define AGES_UIFLOW_CATALOG_HPP

#include "ages/epic/ages_uiflow_epic.h"

namespace ages {
namespace uiflow {

struct Catalog {
    explicit Catalog(Host host) : words(host) {}
    uint64_t id = 0;
    Array<uint32_t> words;  // the blob, aligned
    const ages_uiflow_catalog_header* header = nullptr;
    const ages_uiflow_action_def* actions = nullptr;
    const ages_uiflow_key_def* keys = nullptr;
    const ages_uiflow_glyph_def* glyphs = nullptr;
    const ages_uiflow_family_rule* rules = nullptr;

    const ages_uiflow_action_def* action(uint32_t action_id) const;
    // 0 if the catalog has no image for the key.
    uint32_t glyph_of(uint32_t key_id, uint32_t family_id) const;
};

// The catalog of a player, or null.
const Catalog* catalog_of(const Context& ctx, uint64_t catalog_id);

}  // namespace uiflow
}  // namespace ages

#endif
