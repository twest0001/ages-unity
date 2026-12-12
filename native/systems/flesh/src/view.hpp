// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reading the host's strided input views.
#ifndef AGES_FLESH_VIEW_HPP
#define AGES_FLESH_VIEW_HPP

#include <string.h>

#include "ages/ages_abi.h"

namespace ages {
namespace flesh {

// A view that is empty, or holds `count` elements of at least `element` bytes.
inline bool view_ok(const ages_cview& v, uint32_t element)
{
    return v.count == 0 || (v.data && v.stride >= element);
}

template <class T>
inline T read_at(const ages_cview& v, uint64_t i)
{
    T out;
    memcpy(&out, static_cast<const unsigned char*>(v.data) + i * v.stride, sizeof(T));
    return out;
}

inline bool finite3(ages_vec3 v) { return v.x - v.x == 0.0f && v.y - v.y == 0.0f && v.z - v.z == 0.0f; }

} // namespace flesh
} // namespace ages

#endif
