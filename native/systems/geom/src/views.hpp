// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reading and writing the caller's ages_cview / ages_view arrays.
#ifndef AGES_GEOM_VIEWS_HPP
#define AGES_GEOM_VIEWS_HPP

#include <string.h>

#include "ages/ages_abi.h"

namespace ages {
namespace geom {

// True if the view holds at least `count` elements of `size` bytes.
inline bool view_holds(const ages_cview& v, uint64_t count, uint32_t size)
{
    return count == 0 || (v.data && v.count >= count && v.stride >= size);
}
inline bool view_holds(const ages_view& v, uint64_t count, uint32_t size)
{
    return count == 0 || (v.data && v.count >= count && v.stride >= size);
}

// Element i of a view, copied out (host arrays need not be aligned).
inline void view_read(const ages_cview& v, uint64_t i, void* out, size_t bytes)
{
    memcpy(out, static_cast<const char*>(v.data) + i * v.stride, bytes);
}
inline void view_write(const ages_view& v, uint64_t i, const void* in, size_t bytes)
{
    memcpy(static_cast<char*>(v.data) + i * v.stride, in, bytes);
}

}  // namespace geom
}  // namespace ages

#endif
