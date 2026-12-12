// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A bounded UTF-8 writer for the description calls: counts past the capacity so
// the caller can report the size it needs.
#ifndef AGES_GPLAY_TEXT_HPP
#define AGES_GPLAY_TEXT_HPP

#include <stdint.h>

#include "ages/ages_abi.h"

namespace ages {
namespace gplay {

struct Text {
    char* out;
    uint32_t capacity;
    uint32_t length;

    void put(char c)
    {
        if (out && length + 1u < capacity) out[length] = c;
        ++length;
    }
    void put(const char* s)
    {
        for (; *s; ++s) put(*s);
    }
    void put(const char* s, uint32_t n)
    {
        for (uint32_t i = 0; i < n; ++i) put(s[i]);
    }
    // NUL-terminates and reports the length (NUL excluded).
    ages_result finish(uint32_t* out_len)
    {
        *out_len = length;
        if (out && capacity) out[length < capacity ? length : capacity - 1u] = 0;
        return length < capacity ? AGES_OK : AGES_ERR_BUFFER_TOO_SMALL;
    }
};

}  // namespace gplay
}  // namespace ages

#endif
