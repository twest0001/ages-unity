// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Copy batches: the compatibility matrix, promotions, saturation and bounds.
#include <math.h>

#include "gplay_test.hpp"

using namespace gptest;

namespace {

Bytes batch(const std::vector<ages_gplay_bind_copy_def>& copies, uint32_t blocks = 2)
{
    const ages_gplay_bind_header h = {AGES_GPLAY_BIND_MAGIC, AGES_GPLAY_ASSET_VERSION,
                                      uint32_t(sizeof(ages_gplay_bind_header)
                                               + copies.size() * sizeof(ages_gplay_bind_copy_def)),
                                      uint32_t(copies.size()), blocks, 0};
    Bytes b;
    append(b, h);
    for (const auto& c : copies) append(b, c);
    return b;
}

// Runs one copy from `in` into a value of type Out.
template <class Out, class In>
Out convert(Library& lib, uint32_t src_type, uint32_t dst_type, In in)
{
    uint32_t compat = 0, type = 0;
    CHECK(lib.api->bind_compat(lib.ctx, src_type, dst_type, &compat, &type) == AGES_OK);
    CHECK(compat != AGES_GPLAY_BIND_INCOMPATIBLE);
    const uint32_t size = type == AGES_GPLAY_COPY_PLAIN ? uint32_t(sizeof(In)) : 0u;
    CHECK(lib.add(1, batch({{0, 1, 0, 0, type, size}})) == AGES_OK);
    Out out = Out();
    const ages_gplay_bind_block blocks[2] = {{&in, sizeof(in)}, {&out, sizeof(out)}};
    const ages_cview view = {blocks, 2, sizeof(blocks[0]), 0};
    CHECK(lib.api->bind_copy_range(lib.ctx, 1, &view, 0, 1) == AGES_OK);
    return out;
}

void promotions()
{
    Library lib;
    CHECK(convert<int32_t>(lib, AGES_GPLAY_BIND_TYPE_BOOL, AGES_GPLAY_BIND_TYPE_INT32, uint8_t(7)) == 1);
    CHECK(convert<double>(lib, AGES_GPLAY_BIND_TYPE_BYTE, AGES_GPLAY_BIND_TYPE_DOUBLE, uint8_t(200)) == 200.0);
    CHECK(convert<int64_t>(lib, AGES_GPLAY_BIND_TYPE_INT32, AGES_GPLAY_BIND_TYPE_INT64, int32_t(-5)) == -5);
    CHECK(convert<float>(lib, AGES_GPLAY_BIND_TYPE_UINT32, AGES_GPLAY_BIND_TYPE_FLOAT, uint32_t(3)) == 3.0f);
    CHECK(convert<int32_t>(lib, AGES_GPLAY_BIND_TYPE_FLOAT, AGES_GPLAY_BIND_TYPE_INT32, -2.9f) == -2);
    CHECK(convert<int32_t>(lib, AGES_GPLAY_BIND_TYPE_FLOAT, AGES_GPLAY_BIND_TYPE_INT32, NAN) == 0);
    CHECK(convert<int32_t>(lib, AGES_GPLAY_BIND_TYPE_FLOAT, AGES_GPLAY_BIND_TYPE_INT32, 1e20f) == INT32_MAX);
    CHECK(convert<int64_t>(lib, AGES_GPLAY_BIND_TYPE_DOUBLE, AGES_GPLAY_BIND_TYPE_INT64, -1e30) == INT64_MIN);
    CHECK(convert<float>(lib, AGES_GPLAY_BIND_TYPE_DOUBLE, AGES_GPLAY_BIND_TYPE_FLOAT, 0.5) == 0.5f);
    CHECK(convert<uint32_t>(lib, AGES_GPLAY_BIND_TYPE_PLAIN, AGES_GPLAY_BIND_TYPE_PLAIN, uint32_t(9)) == 9u);

    uint32_t compat = 9, type = 9;
    CHECK(lib.api->bind_compat(lib.ctx, AGES_GPLAY_BIND_TYPE_INT64, AGES_GPLAY_BIND_TYPE_INT32, &compat, &type)
          == AGES_OK);
    CHECK(compat == AGES_GPLAY_BIND_INCOMPATIBLE && type == AGES_GPLAY_COPY_NONE);
}

void bounds_and_validation()
{
    Library lib;
    CHECK(lib.add(1, batch({{0, 2, 0, 0, AGES_GPLAY_COPY_PLAIN, 4}})) == AGES_ERR_CORRUPT_DATA);
    CHECK(lib.add(1, batch({{0, 1, 0, 0, 4u /* a copy type flat blocks lack */, 0}})) == AGES_ERR_CORRUPT_DATA);
    // The first copy runs off the source, the second off the destination.
    CHECK(lib.add(1, batch({{0, 1, 2, 0, AGES_GPLAY_COPY_PLAIN, 4}, {0, 1, 0, 2, AGES_GPLAY_COPY_PLAIN, 4}}))
          == AGES_OK);
    uint32_t in = 0x01020304u, out = 0xAAAAAAAAu;
    const ages_gplay_bind_block blocks[2] = {{&in, sizeof(in)}, {&out, sizeof(out)}};
    const ages_cview view = {blocks, 2, sizeof(blocks[0]), 0};
    CHECK(lib.api->bind_copy_range(lib.ctx, 1, &view, 0, 1) == AGES_OK);
    CHECK(out == 0xAAAAAAAAu);
}

}  // namespace

int main()
{
    promotions();
    bounds_and_validation();
    printf("AGES-PASS GP-A-5 copy types, saturation and bounds\n");
    return 0;
}
