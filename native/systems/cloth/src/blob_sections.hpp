// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// blob_sections.hpp - section lookup in a blob that validate_asset or
// validate_binding has already accepted. deform_api.cpp uses it for the render
// vertex sections BindingView does not carry (RPOS, RNRM, RTAN, RINL).
#ifndef AGES_CLOTH_BLOB_SECTIONS_HPP
#define AGES_CLOTH_BLOB_SECTIONS_HPP

#include <stddef.h>

#include "asset_view.hpp"

namespace ages {
namespace cloth {

// The section tagged (lod, tag), or null. `header` is the start of the blob.
inline const Section* find_section(const BlobHeader* header, uint32_t tag, int32_t lod)
{
    const Section* table = reinterpret_cast<const Section*>(header + 1);
    for (uint32_t i = 0; i < header->section_count; ++i)
        if (table[i].tag == tag && table[i].lod == lod) return &table[i];
    return nullptr;
}

// The section's elements, or null when there is no such section.
template <class T>
const T* section_data(const BlobHeader* header, uint32_t tag, int32_t lod)
{
    const Section* s = find_section(header, tag, lod);
    return s ? reinterpret_cast<const T*>(reinterpret_cast<const uint8_t*>(header) + s->offset) : nullptr;
}

}  // namespace cloth
}  // namespace ages

#endif
