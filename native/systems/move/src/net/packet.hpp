// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The wire format of net_pack_inputs and net_pack_state. Every packet is
//   magic u32 | version u8 | kind u8 | count u16 | tick i64 | payload | crc32 u32
// little-endian, the CRC over everything before it. Inputs are delta coded
// against the one before them and the owner state is zero-run coded; both are
// lossless, so the receiver simulates from the very numbers the sender had.
// Proxy states are quantized. Packets are untrusted: every read is bounded and
// every value checked.
#ifndef AGES_MOVE_NET_PACKET_HPP
#define AGES_MOVE_NET_PACKET_HPP

#include <stdint.h>

#include "ages/ages_move.h"
#include "epic/np/np.hpp"
#include "src/sim/full_state.hpp"

namespace ages {
namespace move {
namespace net {

constexpr uint32_t kMagic = AGES_FOURCC('A', 'M', 'N', 'P');
constexpr uint8_t kWireVersion = 1;
constexpr uint8_t kKindInputs = 1;
constexpr uint8_t kKindOwner = 2;
constexpr uint8_t kKindProxy = 3;

constexpr uint32_t kHeadBytes = 16;
constexpr uint32_t kCrcBytes = 4;
// Larger than anything the encoders write.
constexpr uint32_t kMaxPacketBytes = 4096;
constexpr int64_t kMaxTick = int64_t(1) << 60;

struct Head {
    uint8_t kind;
    uint16_t count;
    int64_t tick;
};

// Writes into a fixed buffer; `size` keeps counting after it is full.
struct Writer {
    uint8_t* data;
    uint32_t capacity;
    uint32_t size;

    bool fits() const { return size <= capacity; }
    void bytes(const void* p, uint32_t n);
    template <class T>
    void put(const T& v)
    {
        bytes(&v, uint32_t(sizeof(T)));
    }
    void varint(uint64_t v);
    void zigzag(int64_t v) { varint((uint64_t(v) << 1) ^ uint64_t(v >> 63)); }
};

// Bounded reads; `bad` is sticky and a failed read yields zeros.
struct Reader {
    const uint8_t* data;
    uint32_t size;
    uint32_t at;
    bool bad;

    void bytes(void* out, uint32_t n);
    template <class T>
    T get()
    {
        T v;
        bytes(&v, uint32_t(sizeof(T)));
        return v;
    }
    uint64_t varint();
    int64_t zigzag()
    {
        const uint64_t v = varint();
        return int64_t(v >> 1) ^ -int64_t(v & 1u);
    }
    bool done() const { return !bad && at == size; }
};

void begin_packet(Writer& w, uint8_t kind, uint16_t count, int64_t tick);
// Appends the CRC.
void end_packet(Writer& w);
// Checks length, magic, version and CRC; `payload` covers what is between.
bool open_packet(const void* data, uint32_t size, Head& head, Reader& payload);

// `inputs` in tick order, oldest first.
void write_inputs(Writer& w, const ages_move_input* inputs, uint32_t count);
bool read_inputs(Reader& r, ages_move_input* inputs, uint32_t count);

void write_owner(Writer& w, int64_t consumed_tick, const sim::FullState& state);
bool read_owner(Reader& r, int64_t& consumed_tick, sim::FullState& state);

// `meters_per_unit` scales the quantization steps. `out.tick` is the head's.
void write_proxy(Writer& w, const sim::np::ProxySample& s, float meters_per_unit);
bool read_proxy(Reader& r, sim::np::ProxySample& out, float meters_per_unit);

// The input a delta starts from, and the one used before any arrives.
ages_move_input neutral_input();

}  // namespace net
}  // namespace move
}  // namespace ages

#endif
