// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Trajectory prediction with critically damped springs (our own maths).
#ifndef AGES_MOTION_TRAJECTORY_HPP
#define AGES_MOTION_TRAJECTORY_HPP

#include "ages/ages_motion.h"

namespace ages {
namespace motion {

// Writes desc.sample_count samples at times k * sample_dt, k = 1..sample_count
// (time 0 is the character's current transform, which the caller already has).
ages_result trajectory_predict(const ages_trajectory_predict_desc* desc, ages_trajectory_sample* out);

}  // namespace motion
}  // namespace ages

#endif
