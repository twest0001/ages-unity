// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Targeting requests, shared by the table functions (src/target_api.cpp) and
// the task rules (epic/src/target_tasks.cpp).
#ifndef AGES_GPLAY_TARGET_INTERNAL_HPP
#define AGES_GPLAY_TARGET_INTERNAL_HPP

#include "src/iface_target.hpp"

namespace ages {
namespace gplay {

struct Request {
    Asset* asset;
    uint64_t user, instigator, source;
    ages_transform source_transform;
    ages_quat aim;
    ages_vec3 source_location;
    uint32_t flags;
    uint32_t status;      // AGES_GPLAY_STATUS_*
    uint32_t task_index;
    uint32_t target_count;
    uint32_t ignored_count;
    uint32_t overflowed;  // the drop of extra targets was already logged
    uint64_t ignored[AGES_GPLAY_MAX_IGNORED];
    ages_gplay_target_hit* hits;  // AGES_GPLAY_MAX_TARGETS entries
};

struct TargetWorld {
    HandlePool pool;
    Array<Request> requests;  // by pool slot index
    explicit TargetWorld(Host host) : pool(host), requests(host) {}
};

namespace target {

// How many tasks the preset has.
uint32_t task_count(const Asset& preset);
// Runs the current task. True: it needs the host and `job` is filled (the
// caller sets job->request). False: it ran here.
bool run_task(ages_plugin_ctx& ctx, Request& r, ages_gplay_target_job* job);
// Applies the host's answer to the current task. AGES_ERR_INVALID_ARG leaves
// the request as it was.
ages_result apply_reply(ages_plugin_ctx& ctx, Request& r, const ages_gplay_target_reply& reply);

}  // namespace target
}  // namespace gplay
}  // namespace ages

#endif
