// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/net/packet.hpp"

#include <string.h>

#include "ages/core/blob.hpp"

namespace ages {
namespace move {
namespace net {

namespace {

constexpr uint32_t kInputWords = sizeof(ages_move_input) / 4u;
static_assert(sizeof(ages_move_input) == kInputWords * 4u && kInputWords <= 32u, "one mask bit per word");

constexpr uint32_t kMaxZeroRunSkip = 3;  // shorter zero runs stay literals

constexpr uint8_t kProxyHasBase = 1;

constexpr float kQuatScale = 32767.0f * 1.41421356f;  // the three small components lie within 1/sqrt(2)

bool finite(float v) { return sim::is_finite(v); }
bool finite3(const ages_vec3& v) { return sim::Vec3(v).is_finite(); }

void write_zero_runs(Writer& w, const uint8_t* p, uint32_t n)
{
    uint32_t at = 0;
    while (at < n) {
        uint32_t zeros = 0;
        while (at + zeros < n && p[at + zeros] == 0) ++zeros;
        const uint32_t start = at + zeros;
        uint32_t end = start;
        while (end < n) {
            uint32_t run = 0;
            while (end + run < n && p[end + run] == 0 && run < kMaxZeroRunSkip) ++run;
            if (run == kMaxZeroRunSkip) break;
            end += run ? run : 1u;
        }
        w.varint(zeros);
        w.varint(end - start);
        w.bytes(p + start, end - start);
        at = end;
    }
}

bool read_zero_runs(Reader& r, uint8_t* out, uint32_t n)
{
    uint32_t at = 0;
    while (at < n && !r.bad) {
        const uint64_t zeros = r.varint();
        const uint64_t literals = r.varint();
        if (zeros > n - at || literals > n - at - zeros || (zeros == 0 && literals == 0)) return false;
        memset(out + at, 0, size_t(zeros));
        at += uint32_t(zeros);
        r.bytes(out + at, uint32_t(literals));
        at += uint32_t(literals);
    }
    return !r.bad;
}

int64_t quantize(float v, float step)
{
    const double q = double(v) / double(step);
    if (!(q > -4.0e15 && q < 4.0e15)) return 0;
    return sim::np::round_to_int(q);
}

void write_vec(Writer& w, const ages_vec3& v, float step)
{
    w.zigzag(quantize(v.x, step));
    w.zigzag(quantize(v.y, step));
    w.zigzag(quantize(v.z, step));
}

ages_vec3 read_vec(Reader& r, float step)
{
    ages_vec3 v;
    v.x = float(double(r.zigzag()) * double(step));
    v.y = float(double(r.zigzag()) * double(step));
    v.z = float(double(r.zigzag()) * double(step));
    return v;
}

// The largest component is dropped and recovered from the unit length.
void write_quat(Writer& w, const ages_quat& q)
{
    const float c[4] = {q.x, q.y, q.z, q.w};
    uint8_t largest = 0;
    for (uint8_t i = 1; i < 4; ++i)
        if (sim::abs(c[i]) > sim::abs(c[largest])) largest = i;
    const float sign = c[largest] < 0.0f ? -1.0f : 1.0f;
    w.put(largest);
    for (uint8_t i = 0; i < 4; ++i) {
        if (i == largest) continue;
        const float scaled = sim::clamp(c[i] * sign * kQuatScale, -32767.0f, 32767.0f);
        w.put(int16_t(sim::np::round_to_int(finite(scaled) ? double(scaled) : 0.0)));
    }
}

bool read_quat(Reader& r, ages_quat& out)
{
    const uint8_t largest = r.get<uint8_t>();
    if (largest > 3) return false;
    float c[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float rest = 1.0f;
    for (uint8_t i = 0; i < 4; ++i) {
        if (i == largest) continue;
        c[i] = float(r.get<int16_t>()) / kQuatScale;
        rest -= c[i] * c[i];
    }
    c[largest] = sim::sqrt(sim::max(0.0f, rest));
    out = ages::dmath::quat_normalize(ages_quat{c[0], c[1], c[2], c[3]});
    return !r.bad;
}

}  // namespace

// ---- byte streams ------------------------------------------------------------------

void Writer::bytes(const void* p, uint32_t n)
{
    if (n && size + n <= capacity) memcpy(data + size, p, n);
    size += n;
}

void Writer::varint(uint64_t v)
{
    while (v >= 0x80u) {
        put(uint8_t(v | 0x80u));
        v >>= 7;
    }
    put(uint8_t(v));
}

void Reader::bytes(void* out, uint32_t n)
{
    if (!n) return;
    if (bad || n > size - at) {
        bad = true;
        memset(out, 0, n);
        return;
    }
    memcpy(out, data + at, n);
    at += n;
}

uint64_t Reader::varint()
{
    uint64_t v = 0;
    for (uint32_t shift = 0; shift < 64; shift += 7) {
        const uint8_t b = get<uint8_t>();
        v |= uint64_t(b & 0x7fu) << shift;
        if (!(b & 0x80u)) return v;
    }
    bad = true;
    return 0;
}

// ---- framing -----------------------------------------------------------------------

void begin_packet(Writer& w, uint8_t kind, uint16_t count, int64_t tick)
{
    w.put(kMagic);
    w.put(kWireVersion);
    w.put(kind);
    w.put(count);
    w.put(tick);
}

void end_packet(Writer& w)
{
    const uint32_t crc = w.size <= w.capacity ? ages::crc32(w.data, w.size) : 0u;
    w.put(crc);
}

bool open_packet(const void* data, uint32_t size, Head& head, Reader& payload)
{
    if (!data || size < kHeadBytes + kCrcBytes || size > kMaxPacketBytes) return false;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t crc = 0;
    memcpy(&crc, p + size - kCrcBytes, kCrcBytes);
    if (crc != ages::crc32(p, size - kCrcBytes)) return false;
    Reader r = {p, size - kCrcBytes, 0, false};
    const uint32_t magic = r.get<uint32_t>();
    const uint8_t version = r.get<uint8_t>();
    head.kind = r.get<uint8_t>();
    head.count = r.get<uint16_t>();
    head.tick = r.get<int64_t>();
    payload = r;
    return magic == kMagic && version == kWireVersion && head.tick >= 0 && head.tick <= kMaxTick;
}

// ---- inputs -------------------------------------------------------------------------

ages_move_input neutral_input()
{
    ages_move_input in;
    memset(&in, 0, sizeof(in));
    in.control_rotation.w = 1.0f;
    in.root_motion_rotation.w = 1.0f;
    return in;
}

void write_inputs(Writer& w, const ages_move_input* inputs, uint32_t count)
{
    ages_move_input previous = neutral_input();
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t now[kInputWords], before[kInputWords];
        memcpy(now, &inputs[i], sizeof(now));
        memcpy(before, &previous, sizeof(before));
        uint32_t mask = 0;
        for (uint32_t k = 0; k < kInputWords; ++k)
            if (now[k] != before[k]) mask |= 1u << k;
        w.varint(mask);
        for (uint32_t k = 0; k < kInputWords; ++k)
            if (mask & (1u << k)) w.put(now[k]);
        previous = inputs[i];
    }
}

bool read_inputs(Reader& r, ages_move_input* inputs, uint32_t count)
{
    ages_move_input previous = neutral_input();
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t words[kInputWords];
        memcpy(words, &previous, sizeof(words));
        const uint64_t mask = r.varint();
        if (mask >> kInputWords) return false;
        for (uint32_t k = 0; k < kInputWords; ++k)
            if (mask & (uint64_t(1) << k)) words[k] = r.get<uint32_t>();
        memcpy(&inputs[i], words, sizeof(words));
        previous = inputs[i];
    }
    return !r.bad;
}

// ---- owner state ----------------------------------------------------------------------

void write_owner(Writer& w, int64_t consumed_tick, const sim::FullState& state)
{
    w.put(consumed_tick);
    w.put(uint32_t(sim::kSimStateVersion));
    w.put(uint32_t(sizeof(sim::FullState)));
    uint8_t bytes[sizeof(sim::FullState)];
    memcpy(bytes, &state, sizeof(bytes));
    write_zero_runs(w, bytes, uint32_t(sizeof(bytes)));
}

bool read_owner(Reader& r, int64_t& consumed_tick, sim::FullState& state)
{
    consumed_tick = r.get<int64_t>();
    const uint32_t version = r.get<uint32_t>();
    const uint32_t size = r.get<uint32_t>();
    if (r.bad || consumed_tick < -1 || consumed_tick > kMaxTick || version != sim::kSimStateVersion
        || size != sizeof(sim::FullState))
        return false;
    uint8_t bytes[sizeof(sim::FullState)];
    if (!read_zero_runs(r, bytes, size)) return false;
    memcpy(static_cast<void*>(&state), bytes, sizeof(bytes));
    return true;
}

// ---- proxy state -----------------------------------------------------------------------

void write_proxy(Writer& w, const sim::np::ProxySample& s, float meters_per_unit)
{
    const sim::Units units = {meters_per_unit};
    const float position_step = units.cm(sim::np::kPositionStepCm);
    const float velocity_step = units.cm(sim::np::kVelocityStepCm);
    const uint8_t flags = s.base_body ? kProxyHasBase : 0;
    w.put(flags);
    write_vec(w, s.position, position_step);
    write_vec(w, s.velocity, velocity_step);
    write_quat(w, s.orientation);
    w.put(s.mode);
    w.put(s.flags);
    w.put(s.half_height);
    if (flags & kProxyHasBase) {
        w.put(s.base_body);
        w.put(s.base_bone);
        write_vec(w, s.base_position, position_step);
        write_quat(w, s.base_rotation);
    }
}

bool read_proxy(Reader& r, sim::np::ProxySample& out, float meters_per_unit)
{
    const sim::Units units = {meters_per_unit};
    const float position_step = units.cm(sim::np::kPositionStepCm);
    const float velocity_step = units.cm(sim::np::kVelocityStepCm);
    memset(&out, 0, sizeof(out));
    out.base_rotation = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    const uint8_t flags = r.get<uint8_t>();
    if (flags & ~kProxyHasBase) return false;
    out.position = read_vec(r, position_step);
    out.velocity = read_vec(r, velocity_step);
    if (!read_quat(r, out.orientation)) return false;
    out.mode = r.get<uint32_t>();
    out.flags = r.get<uint32_t>();
    out.half_height = r.get<float>();
    if (flags & kProxyHasBase) {
        out.base_body = r.get<uint64_t>();
        out.base_bone = r.get<uint32_t>();
        out.base_position = read_vec(r, position_step);
        if (!read_quat(r, out.base_rotation) || out.base_body == 0) return false;
    }
    return !r.bad && finite3(out.position) && finite3(out.velocity) && finite3(out.base_position)
        && finite(out.half_height) && out.half_height > 0.0f;
}

}  // namespace net
}  // namespace move
}  // namespace ages
