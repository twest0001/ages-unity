// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The host-query broker (DESIGN.md section 7.6): queries leave between waves,
// answers come back in any order, and the task resumes once all are in.
#include "src/internal.hpp"

namespace ages {
namespace pcg {

ages_result queries_fetch(ages_plugin_ctx* ctx, ages_pcg_world h, ages_pcg_query* out, uint32_t capacity, uint32_t* count)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    uint32_t n = 0;
    for (PendingQuery& q : w->queries) {
        if (n == capacity) break;
        if (q.fetched) continue;
        out[n++] = q.task->queries.queries[q.index];
        q.fetched = 1;
    }
    *count = n;
    return AGES_OK;
}

ages_result queries_submit(ages_plugin_ctx* ctx, ages_pcg_world h, const ages_pcg_query_result* results, uint32_t count)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (count && !results) return AGES_ERR_INVALID_ARG;
    // Answered entries are marked by a null task and squeezed out at the end.
    uint32_t unknown = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t id = results[i].query_id;
        uint32_t lo = 0, hi = w->queries.size();
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (w->queries[mid].id < id) lo = mid + 1;
            else hi = mid;
        }
        if (lo >= w->queries.size() || w->queries[lo].id != id || !w->queries[lo].task) {
            ++unknown;
            continue;
        }
        Task* t = w->queries[lo].task;
        const uint32_t index = w->queries[lo].index;
        w->queries[lo].task = nullptr;
        t->queries.answers[index] = results[i];
        t->queries.answered[index] = 1;
        if (t->unanswered && --t->unanswered == 0 && t->status == TaskStatus::WaitingHost) t->status = TaskStatus::Ready;
    }
    uint32_t keep = 0;
    for (uint32_t i = 0; i < w->queries.size(); ++i)
        if (w->queries[i].task) w->queries[keep++] = w->queries[i];
    w->queries.resize(keep);
    if (unknown) w->host.logf(AGES_LOG_DEBUG, kSystem, "%u query results with unknown ids ignored", unknown);
    return AGES_OK;
}

}  // namespace pcg
}  // namespace ages
