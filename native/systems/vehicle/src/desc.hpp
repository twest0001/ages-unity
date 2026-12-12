// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// desc.hpp - vehicle setups: validation, the one-allocation deep copy the
// library keeps (in ABI units), and its state blob form.
#ifndef AGES_VEHICLE_DESC_HPP
#define AGES_VEHICLE_DESC_HPP

#include "ages/ages_vehicle.h"
#include "ages/core/blob.hpp"

namespace ages {
namespace vehicle {

// Sizes, versions, counts, pointers, finite floats, sorted curves, unit axes
// and value ranges. Nothing is read past what the counts allow.
bool desc_valid(const ages_vehicle_desc& desc);

// A deep copy of a valid desc, curves included, in one block from `host`
// (free it with host.free). Pointers in the copy stay inside the block and its
// padding is zeroed. Null when out of memory.
ages_vehicle_desc* desc_copy(const Host& host, const ages_vehicle_desc& desc);

// Serialise a copy made by desc_copy into the current chunk.
bool desc_write(BlobWriter& w, const ages_vehicle_desc& desc);

// Read what desc_write wrote and return a new copy (desc_copy's ownership).
// The result has passed desc_valid. *out is null on failure.
ages_result desc_read(BlobReader& r, const Host& host, ages_vehicle_desc** out);

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_DESC_HPP
