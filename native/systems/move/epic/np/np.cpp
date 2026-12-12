// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/NetworkPrediction/Source/NetworkPrediction/Public/Services/NetworkPredictionService_{Input,Rollback,Interpolate}.inl,
//   Public/NetworkPredictionSerialization.h,
//   Engine/Plugins/Experimental/Mover/Source/Mover/Private/MoverDataModelTypes.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/np/np.hpp"

namespace ages {
namespace move {
namespace sim {
namespace np {

// ---- remote input ------------------------------------------------------------

void remote_input_reset(RemoteInput& r)
{
    r.last_received = -1;
    r.last_consumed = -1;
    r.fault = 1u;  // start in fault so that the buffer fills first
    r.fault_limit = kStartFaultLimit;
}

void remote_input_receive(RemoteInput& r, int64_t first, int64_t newest)
{
    // The client's numbering does not start at zero here, as it does in the
    // original: consumption starts with the oldest input of the first packet.
    if (r.last_received < 0) r.last_consumed = first - 1;
    if (newest > r.last_received) r.last_received = newest;
}

int64_t remote_input_consume(RemoteInput& r)
{
    if (r.last_received < 0) return -1;
    const int64_t buffered = r.last_received - r.last_consumed;
    // Overflow: drop the oldest.
    if (buffered >= int64_t(kInputCapacity)) r.last_consumed = r.last_received - int64_t(kInputCapacity) + 1;
    if (r.fault != 0u) {
        if (buffered < r.fault_limit) return -1;
        r.fault = 0u;
    } else if (buffered <= 0) {
        // Starved: wait longer before resuming, each time it happens.
        r.fault = 1u;
        const int32_t cap = kMaxFaultLimit < int32_t(kInputCapacity) ? kMaxFaultLimit : int32_t(kInputCapacity);
        r.fault_limit = r.fault_limit + 1 < cap ? r.fault_limit + 1 : cap;
        return -1;
    }
    return ++r.last_consumed;
}

// ---- reconcile -----------------------------------------------------------------

bool should_reconcile(const ages_move_sync_state& predicted, const ages_move_sync_state& authority, float tolerance)
{
    if (predicted.mode != authority.mode) return true;
    if (predicted.base_body != authority.base_body || predicted.base_bone != authority.base_bone) return true;
    Vec3 a(predicted.position);
    Vec3 b(authority.position);
    if (predicted.base_body != 0u) {
        a = Quat(predicted.base_rotation).unrotate(a - Vec3(predicted.base_position));
        b = Quat(authority.base_rotation).unrotate(b - Vec3(authority.base_position));
    }
    const Vec3 d = a - b;
    // Per axis, as FVector::Equals; an axis swap or mirror gives the same answer.
    return abs(d.x) > tolerance || abs(d.y) > tolerance || abs(d.z) > tolerance;  // AGES-AXIS-OK: per-axis tolerance
}

double rebase_ms(double ms, int64_t offset, double tick_seconds)
{
    if (offset == 0 || !__builtin_isfinite(ms) || ms > 1.0e15 || ms < -1.0e15) return ms;
    const int64_t frame = round_to_int(ms / (tick_seconds * 1000.0));
    // A time on a frame boundary is recomputed the way the tick computes it, so
    // that it is the same number on the client.
    if (double(frame) * tick_seconds * 1000.0 == ms) return double(frame - offset) * tick_seconds * 1000.0;
    return ms - double(offset) * tick_seconds * 1000.0;
}

// ---- proxies -------------------------------------------------------------------

void proxy_reset(ProxyBuffer& b)
{
    memset(static_cast<void*>(&b), 0, sizeof(b));
    b.render = -1;
}

void proxy_push(ProxyBuffer& b, const ProxySample& s)
{
    uint32_t at = b.count;
    while (at > 0u && b.samples[at - 1u].tick > s.tick) --at;
    if (at > 0u && b.samples[at - 1u].tick == s.tick) return;
    if (b.count == kProxySamples) {
        if (at == 0u) return;  // older than everything kept
        for (uint32_t i = 1u; i < at; ++i) b.samples[i - 1u] = b.samples[i];
        --at;
    } else {
        for (uint32_t i = b.count; i > at; --i) b.samples[i] = b.samples[i - 1u];
        ++b.count;
    }
    b.samples[at] = s;
}

void proxy_advance(ProxyBuffer& b, int64_t delay)
{
    if (b.count == 0u) return;
    const int64_t newest = b.samples[b.count - 1u].tick;
    const int64_t oldest = b.samples[0].tick;
    const int64_t target = newest - delay;
    if (b.render < 0) {
        b.render = target;
    } else {
        ++b.render;
        if (b.render > target + delay || b.render < target - delay) b.render = target;
    }
    if (b.render < oldest) b.render = oldest;
    if (b.render > newest) b.render = newest;
}

bool proxy_sample(const ProxyBuffer& b, int64_t tick, float teleport_distance, ProxySample& out)
{
    if (b.count == 0u) return false;
    uint32_t to = 0u;
    while (to + 1u < b.count && b.samples[to].tick < tick) ++to;
    const ProxySample& next = b.samples[to];
    out = next;
    if (next.tick <= tick || to == 0u) return true;
    const ProxySample& prev = b.samples[to - 1u];
    const Vec3 from(prev.position);
    if ((Vec3(next.position) - from).size_squared() > teleport_distance * teleport_distance) return true;

    // Everything else (mode, base, flags) is the later state's.
    const float t = float(tick - prev.tick) / float(next.tick - prev.tick);
    out.tick = tick;
    out.position = from + (Vec3(next.position) - from) * t;
    out.velocity = Vec3(prev.velocity) + (Vec3(next.velocity) - Vec3(prev.velocity)) * t;
    const Quat qa(prev.orientation);
    const Quat qb(next.orientation);
    const float sign = qa.x * qb.x + qa.y * qb.y + qa.z * qb.z + qa.w * qb.w < 0.0f ? -1.0f : 1.0f;  // AGES-AXIS-OK: quaternion dot
    out.orientation = Quat(lerp(qa.x, qb.x * sign, t), lerp(qa.y, qb.y * sign, t), lerp(qa.z, qb.z * sign, t),  // AGES-AXIS-OK: quaternion blend
                           lerp(qa.w, qb.w * sign, t))
                          .normalized();
    return true;
}

}  // namespace np
}  // namespace sim
}  // namespace move
}  // namespace ages
