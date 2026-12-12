// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The copy rules as our own code sees them. Implemented in epic/src/bind.cpp.
#ifndef AGES_GPLAY_IFACE_BIND_HPP
#define AGES_GPLAY_IFACE_BIND_HPP

#include "ages/ages_gplay.h"

namespace ages {
namespace gplay {
namespace bind {

struct Batch {
    uint32_t copy_count;
    uint32_t block_count;
};

// Validates an AGBB blob (4-byte aligned) and fills *out.
ages_result parse(const uint8_t* blob, uint64_t size, Batch* out);
ages_result compat(uint32_t src_type, uint32_t dst_type, uint32_t* out_compat, uint32_t* out_copy_type);
// Runs a parsed batch on one instance; blocks has batch.block_count entries.
void run(const uint8_t* blob, const Batch& batch, const ages_gplay_bind_block* blocks);

}  // namespace bind
}  // namespace gplay
}  // namespace ages

#endif
