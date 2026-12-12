// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/patterns.hpp"

#include <string.h>

#include "src/quantize.hpp"

namespace ages {
namespace mus {

void PatternRegistry::init(Host host)
{
    host_ = host;
    patterns_.init(host);
}

void PatternRegistry::shutdown()
{
    for (Pattern* p : patterns_) host_.destroy(p);
    patterns_.reset();
}

Pattern* PatternRegistry::find(uint64_t id) const
{
    for (Pattern* p : patterns_)
        if (p->id == id) return p;
    return nullptr;
}

ages_result PatternRegistry::add(uint64_t id, const ages_mus_pattern_desc& d)
{
    const bool step_ok = d.step_unit == AGES_MUS_QUANT_BEAT ||
                         (d.step_unit >= AGES_MUS_QUANT_32ND && d.step_unit <= AGES_MUS_QUANT_QUARTER_TRIPLET);
    if (id == 0 || !d.rows || !step_ok || d.row_count < 1 || d.row_count > AGES_MUS_MAX_PATTERN_ROWS ||
        d.page_count < 1 || d.page_count > AGES_MUS_MAX_PATTERN_PAGES || d.steps_per_page < 1 ||
        d.steps_per_page > AGES_MUS_MAX_PATTERN_STEPS)
        return AGES_ERR_INVALID_ARG;
    const uint32_t total = d.row_count * d.page_count;
    for (uint32_t i = 0; i < total; ++i)
        if (d.rows[i].note < 0 || d.rows[i].note > 127 || d.rows[i].velocity < 1 || d.rows[i].velocity > 127)
            return AGES_ERR_INVALID_ARG;

    uint32_t at = AGES_MUS_NONE;
    for (uint32_t i = 0; i < patterns_.size(); ++i)
        if (patterns_[i]->id == id) at = i;
    if (at != AGES_MUS_NONE && __atomic_load_n(&patterns_[at]->holds, __ATOMIC_ACQUIRE)) return AGES_ERR_STATE;
    if (at == AGES_MUS_NONE && patterns_.size() >= AGES_MUS_MAX_PATTERNS) return AGES_ERR_OUT_OF_MEMORY;

    Pattern* p = host_.create<Pattern>();
    if (!p) return AGES_ERR_OUT_OF_MEMORY;
    p->id = id;
    p->row_count = d.row_count;
    p->page_count = d.page_count;
    p->steps_per_page = d.steps_per_page;
    // A beat step is a quarter note: a pattern is not tied to a song's beat map.
    p->step_ticks = d.step_unit == AGES_MUS_QUANT_BEAT ? AGES_MUS_TICKS_PER_QUARTER : unit_ticks(d.step_unit);
    p->flags = d.flags;
    p->rows.init(host_);
    if (!p->rows.resize(total)) {
        host_.destroy(p);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    memcpy(p->rows.data(), d.rows, (size_t)total * sizeof *d.rows);

    if (at != AGES_MUS_NONE) {
        host_.destroy(patterns_[at]);
        patterns_[at] = p;
    } else if (!patterns_.push(p)) {
        host_.destroy(p);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result PatternRegistry::remove(uint64_t id)
{
    for (uint32_t i = 0; i < patterns_.size(); ++i) {
        if (patterns_[i]->id != id) continue;
        if (__atomic_load_n(&patterns_[i]->holds, __ATOMIC_ACQUIRE)) return AGES_ERR_STATE;
        host_.destroy(patterns_[i]);
        patterns_.remove_swap(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

}  // namespace mus
}  // namespace ages
