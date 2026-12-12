// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_geom_exec -> cancel, progress, report and the parallel opt-in.

#include "ops_internal.hpp"

namespace ages {
namespace geom {

Exec::Exec(const ages_geom_exec* exec)
{
    if (!exec) return;
    status_ = check_struct(exec, AGES_GEOM_EXEC_VERSION);
    if (status_ != AGES_OK) return;
    if (exec->report) {
        status_ = check_struct(exec->report, AGES_GEOM_REPORT_VERSION);
        if (status_ != AGES_OK) return;
        report_ = exec->report;
    }
    cancel_ = exec->cancel;
    if (cancel_) {
        progress_.CancelF = [this]() { return __atomic_load_n(cancel_, __ATOMIC_RELAXED) != 0; };
    }
    if (exec->progress) {
        progress_.ProgressOut = exec->progress;
        progress_.PublishProgress();
    }
    if (exec->flags & AGES_GEOM_EXEC_PARALLEL) {
        ages::portcore::parallel_enable();
        parallel_ = true;
    }
}

Exec::~Exec()
{
    if (parallel_) ages::portcore::parallel_disable();
    if (report_) {
        report_->warnings = warnings_;
        report_->_pad0 = 0;
        for (int i = 0; i < 4; ++i) report_->counts[i] = counts_[i];
        for (int i = 0; i < 2; ++i) report_->values[i] = values_[i];
    }
}

ages_result Exec::success()
{
    progress_.SetProgressMessage(FText());
    progress_.AdvanceCurrentScopeProgressBy(1.0f);
    return warnings_ ? AGES_GEOM_PARTIAL : AGES_OK;
}

}  // namespace geom
}  // namespace ages
