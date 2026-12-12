// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSim/Private/AudioMotorModelComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ThrottleStateMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/BoostMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ReverseMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/ResistanceMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/RpmCurveMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/RevLimiterMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/MotorPhysicsSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSimStandardComponents/Private/VelocitySyncMotorSimComponent.cpp
//           Engine/Plugins/Runtime/AudioMotorSim/Source/AudioMotorSim/Public/AudioMotorSimTypes.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - See motor.cpp.
#ifndef AGES_AM_EPIC_MOTOR_MOTOR_HPP
#define AGES_AM_EPIC_MOTOR_MOTOR_HPP

#include <stdint.h>

#include "ages/ages_audiomod.h"

namespace ages {
namespace am {

/* State of one component between updates; the meaning of a, b and flags
 * depends on its kind. Saved in the state blob. */
struct MotorComponentState {
    float a;
    float b;
    uint32_t flags;
    uint32_t _pad0;
};
static_assert(sizeof(MotorComponentState) == 16, "state layout");

/* What the components share and keep. Saved in the state blob. */
struct MotorRuntime {
    int32_t gear;
    float virtual_speed_kmh;
    float rpm;
    float volume;
    float pitch;
    uint32_t _pad0;
};
static_assert(sizeof(MotorRuntime) == 24, "state layout");

struct MotorModel {
    const ages_am_motor_component* components; /* already in run order */
    uint32_t component_count;
    const ages_am_gear* gears;
    const ages_am_curve_key* keys;
};

void motor_state_init(const MotorModel& model, MotorRuntime& runtime, MotorComponentState* states);

void motor_step(const MotorModel& model, MotorRuntime& runtime, MotorComponentState* states,
                const ages_am_motor_input& input, float dt, ages_am_motor_output& out);

} // namespace am
} // namespace ages

#endif
