// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hooks the core calls into networking and prediction. Track C replaces
// net_stub.cpp with its implementation and deletes the stub.
#ifndef AGES_AB_IFACE_NET_HPP
#define AGES_AB_IFACE_NET_HPP

#include "iface_world.hpp"

namespace ages {
namespace ab {

inline constexpr int32_t kJournalEffect = 1;     // handle = effect, count = stacks
inline constexpr int32_t kJournalLooseTag = 2;   // tag, count = delta
inline constexpr int32_t kJournalCue = 3;        // tag
inline constexpr int32_t kJournalActivation = 4; // handle = activation

struct JournalEntry {
    int32_t kind;
    int32_t count;
    uint64_t actor;
    uint64_t handle;
    uint32_t tag;
    uint32_t _pad0;
};

void net_journal_record(World&, ages_ab_pkey, const JournalEntry&);
void net_mark_dirty(World&, Actor&);
// May a client apply an effect under this key (it is a local key still open)?
bool net_key_predictive(const World&, const ages_ab_pkey&);

// Where a client may run an ability; set by the caller from the definition.
inline constexpr int32_t kNetPredicted = 0;
inline constexpr int32_t kNetLocalOnly = 1;
inline constexpr int32_t kNetServerInitiated = 2;
inline constexpr int32_t kNetServerOnly = 3;
// Client path of try_activate; fills *out.
void net_try_activate(World&, Actor&, Grant&, int32_t policy, const ages_ab_gameplay_event* trigger,
                      ages_ab_activate_result* out);
// Server path of try_activate for a local-only or predicted ability of a remote
// owner: ask that client to try it. False if it cannot be asked (no net world,
// no owner, outbox full).
bool net_ask_client(World&, Actor&, const Grant&, const ages_ab_gameplay_event* trigger);
void net_on_end_or_cancel(World&, Actor&, Activation&, bool cancelled);
void net_on_input(World&, Actor&, const Grant&, bool pressed);  // a grant's input state was set
void net_run_deferred(World&, Actor&, const DeferredItem&);  // kind >= kDeferNetBase
void net_world_destroy(World&);
void net_api_fill(ages_ability_api&);
// ANET chunk: same contract as abl_state_save / abl_state_load.
bool net_state_save(const World&, BlobWriter&);
ages_result net_state_load(World&, BlobReader&, const ages_state_chunk&);

}  // namespace ab
}  // namespace ages

#endif
