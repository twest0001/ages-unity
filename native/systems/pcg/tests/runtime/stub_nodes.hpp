// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Stand-in node kinds and data kinds for the runtime tests, so they do not
// depend on the ported node set. Everything is deterministic.
#ifndef AGES_PCG_TEST_STUB_NODES_HPP
#define AGES_PCG_TEST_STUB_NODES_HPP

#include "ages/ages_pcg_nodes.h"
#include "src/iface/pcg_iface.hpp"

namespace ages {
namespace pcg {

constexpr uint32_t stub_id(const char* s)  // ages_name_id at compile time
{
    uint32_t h = 2166136261u;
    for (; *s; ++s) {
        h ^= uint8_t(*s);
        h *= 16777619u;
    }
    return h;
}

enum : int32_t {
    STUB_EMIT = 10001,   // `count` points inside the cell, in slices
    STUB_COPY = 10002,   // all input points
    STUB_GATE = 10003,   // an even number of points goes to "A", odd to "B"
    STUB_COUNT = 10004,  // one point per input data; CONTENT_CRC
    STUB_SPAWN = 10005,  // one batch per input data
    STUB_RAYS = 10006,   // drops its points with host ray queries
    STUB_FAIL = 10007,   // reports an error
    STUB_SHRINK = 10008, // all points but one; with one or none, the output is off
};

struct StubEmit {
    uint32_t count;
    uint32_t slice;     // points per slice, 0 = one slice
    uint32_t selector;  // string offset; text starting with '.' is rejected
    float margin;       // influence
};
struct StubSpawn {
    uint64_t asset_id;
};
struct StubRays {
    uint32_t rounds;  // 1 or 2 round trips
};
struct StubFail {
    uint32_t fail;
};

constexpr uint32_t kStubIn = AGES_PCG_PIN_IN;
constexpr uint32_t kStubOut = AGES_PCG_PIN_OUT;
inline constexpr PinSpec kInputPins[] = {{stub_id("In"), kStubOut, AGES_PCG_DATA_VOLUME, 0}};
inline constexpr PinSpec kSourcesPins[] = {{stub_id("Out"), kStubOut, AGES_PCG_DATA_ANY, 0}};
inline constexpr PinSpec kEmitPins[] = {{stub_id("In"), kStubIn, AGES_PCG_DATA_ANY, 0},
                                        {stub_id("Out"), kStubOut, AGES_PCG_DATA_POINT, 0}};
inline constexpr PinSpec kCopyPins[] = {{stub_id("In"), kStubIn, AGES_PCG_DATA_ANY, 0},
                                        {stub_id("Out"), kStubOut, AGES_PCG_DATA_POINT, 0}};
inline constexpr PinSpec kGatePins[] = {{stub_id("In"), kStubIn, AGES_PCG_DATA_POINT, 0},
                                        {stub_id("A"), kStubOut, AGES_PCG_DATA_POINT, 0},
                                        {stub_id("B"), kStubOut, AGES_PCG_DATA_POINT, 0}};
inline constexpr PinSpec kSpawnPins[] = {{stub_id("In"), kStubIn, AGES_PCG_DATA_POINT, AGES_PCG_PINF_REQUIRED},
                                         {stub_id("Out"), kStubOut, AGES_PCG_DATA_POINT, 0}};
inline constexpr PinSpec kBranchPins[] = {{stub_id("In"), kStubIn, AGES_PCG_DATA_ANY, 0},
                                          {stub_id("Output A"), kStubOut, AGES_PCG_DATA_ANY, 0},
                                          {stub_id("Output B"), kStubOut, AGES_PCG_DATA_ANY, 0}};
inline constexpr PinSpec kGetParamPins[] = {{stub_id("Out"), kStubOut, AGES_PCG_DATA_POINT, 0}};

// Registers every stub kind (INPUT, GET_SOURCES, GET_PARAM and BRANCH under their
// real numbers) and the stub source constructors.
void register_stubs(NodeRegistry& nodes, DataRegistry& data);

}  // namespace pcg
}  // namespace ages

#endif
