// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/NetworkPrediction/Source/NetworkPrediction/Public/Services/NetworkPredictionService_{Input,Rollback,Interpolate}.inl,
//   Public/NetworkPredictionSettings.h, Public/NetworkPredictionSerialization.h (fixed-tick offset),
//   Engine/Plugins/Experimental/Mover/Source/Mover/Private/MoverDataModelTypes.cpp (ShouldReconcile, Interpolate, NetSerialize quantization, Decay)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The prediction rules the net side (src/net/) follows: the server's remote-input
// buffer, which states disagree enough to reconcile, simulated-proxy
// interpolation, and the wire quantization steps. Plain data and functions; the
// framing and the history glue are ours.
#ifndef AGES_MOVE_EPIC_NP_HPP
#define AGES_MOVE_EPIC_NP_HPP

#include "src/sim/sim_api.hpp"

namespace ages {
namespace move {
namespace sim {
namespace np {

// ---- settings (NetworkPredictionSettings.h) ----------------------------------

constexpr uint32_t kInputCapacity = 32;       // the server's remote input buffer, in inputs
constexpr int32_t kStartFaultLimit = 2;       // buffered inputs needed to start, and to resume at first
constexpr int32_t kMaxFaultLimit = 6;         // MaximumRemoteInputFaultLimit
constexpr uint32_t kInputSendCount = 6;       // FixedTickInputSendCount
constexpr float kInterpolationSeconds = 0.1f; // FixedTickInterpolationBufferedMS
constexpr float kReconcileCm = 5.0f;          // DistErrorTolerance
constexpr float kTeleportCm = 500.0f;         // interpolation snaps instead of blending past this
// How much of the move input a repeated input loses each faulted tick (the
// original defines the decay; the amount is ours).
constexpr float kRepeatDecay = 0.25f;

// ---- quantization (FMoverDefaultSyncState::NetSerialize) ----------------------

constexpr float kPositionStepCm = 0.01f;  // SerializePackedVector<100, 30>
constexpr float kVelocityStepCm = 0.1f;   // SerializePackedVector<10, 16>

// Nearest integer, halves away from zero, without libm. |v| must fit an int64.
inline int64_t round_to_int(double v) { return int64_t(v < 0.0 ? v - 0.5 : v + 0.5); }

// ---- remote input (TRemoteInputService) ---------------------------------------

// Frame numbers are the client's tick numbers. POD: it is part of the state blob.
struct RemoteInput {
    int64_t last_received;  // -1: nothing yet
    int64_t last_consumed;
    uint32_t fault;         // waiting for fault_limit buffered inputs
    int32_t fault_limit;
};
static_assert(sizeof(RemoteInput) == 24, "no padding");

void remote_input_reset(RemoteInput& r);
// A packet with the inputs of ticks [first, newest] arrived.
void remote_input_receive(RemoteInput& r, int64_t first, int64_t newest);
// One server tick. Returns the client tick whose input to use now, or -1 to
// repeat the previous one (nothing received yet, or in fault).
int64_t remote_input_consume(RemoteInput& r);

// ---- reconcile and rollback (ShouldReconcile, TFixedRollbackService) ----------

// True when the authority's state is far enough from the predicted one to roll
// back: another mode or base, or a position more than `tolerance` away on an
// axis (in the base's frame when riding one).
bool should_reconcile(const ages_move_sync_state& predicted, const ages_move_sync_state& authority, float tolerance);

// The earliest diverged frame wins and everything rolls back to it.
inline int64_t earliest_rollback(int64_t pending, int64_t candidate)
{
    return pending < 0 || candidate < pending ? candidate : pending;
}

// A time in the authority's simulation, moved to the client's frame numbering
// (`offset` = authority tick - client tick for the same state).
double rebase_ms(double ms, int64_t offset, double tick_seconds);

// ---- simulated proxies (TFixedInterpolateService) ------------------------------

// One authority state of a proxy, as received.
struct ProxySample {
    int64_t tick;  // authority tick
    ages_vec3 position;
    ages_vec3 velocity;
    ages_vec3 base_position;
    float half_height;
    ages_quat orientation;
    ages_quat base_rotation;
    uint64_t base_body;
    uint32_t base_bone;
    uint32_t mode;
    uint32_t flags;  // AGES_MOVE_SYNC_*
    uint32_t _pad0;
};
static_assert(sizeof(ProxySample) == 104, "no padding");

constexpr uint32_t kProxySamples = 32;

struct ProxyBuffer {
    int64_t render;  // authority tick being shown, -1 before the first sample
    uint32_t count;
    uint32_t _pad0;
    ProxySample samples[kProxySamples];  // ascending tick
};
static_assert(sizeof(ProxyBuffer) == 16 + kProxySamples * sizeof(ProxySample), "no padding");

void proxy_reset(ProxyBuffer& b);
// Inserts in tick order; a repeated tick is ignored, the oldest falls out.
void proxy_push(ProxyBuffer& b, const ProxySample& s);
// One local tick: the shown tick moves on by one and stays `delay` ticks behind
// the newest sample, resynchronising when it drifts too far.
void proxy_advance(ProxyBuffer& b, int64_t delay);
// The state at an authority tick, interpolated between samples and held at the
// ends. False while there are none.
bool proxy_sample(const ProxyBuffer& b, int64_t tick, float teleport_distance, ProxySample& out);

}  // namespace np
}  // namespace sim
}  // namespace move
}  // namespace ages

#endif
