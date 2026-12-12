// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/MotionWarping/Source/MotionWarping/Private/RootMotionModifier.cpp,
//           Engine/Plugins/Animation/MotionWarping/Source/MotionWarping/Private/RootMotionModifier_SkewWarp.cpp,
//           Engine/Plugins/Animation/MotionWarping/Source/MotionWarping/Public/RootMotionModifier.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// One warp window of a playing clip: its state machine and what it does to the
// frame's root motion. The model space is the character transform itself (the
// root at the feet), so there is no separate mesh offset.
#ifndef AGES_MOTION_EPIC_ROOT_MOTION_MODIFIER_HPP
#define AGES_MOTION_EPIC_ROOT_MOTION_MODIFIER_HPP

#include <stdint.h>

#include "ages/ages_motion.h"
#include "ages/epic/ages_motion_defs.h"
#include "ages/animcore/clip.hpp"
#include "ages/animcore/space.hpp"
#include "ages/animcore/transform.hpp"

namespace ages {
namespace motion {
namespace warp {

constexpr uint32_t kWaiting = 0, kActive = 1, kDisabled = 2, kRemoved = 3;

// The settings of one AGES_CLIP_EVENT_WARP event.
struct Window {
    float start, end;
    uint32_t name_id;
    int32_t mode;                    // AGES_WARP_MODE_*
    uint32_t flags;                  // AGES_WARP_FLAG_*
    float rotation_time_multiplier;  // skew mode
    float translation_scale;         // scale mode
    float max_rotation_rate;         // rad/s, 0 = unlimited
};

// The state of one window while its clip plays. Plain data (saved as is).
struct Modifier {
    ages_asset_id clip;
    uint32_t event;  // index into the clip's events
    uint32_t state;  // kWaiting ...
    float actual_start;
    uint32_t has_target;
    uint32_t has_window_start;
    uint32_t _pad0;
    ages_transform window_start_target;
    ages_transform target;
    ages_transform start_transform;
};

// Clip times of the frame.
struct Playback {
    float prev, time;
    float step;  // dt * play rate
};

// False if the event is not a usable warp window.
bool window_of(const ages_clip_event& event, Window* out);

// Whether the window is still alive, and active, at this frame's playback.
void update(Modifier& m, const Window& w, const Playback& p);

// For an active modifier: takes this frame's target (null = none: disabled).
void update_target(Modifier& m, const Window& w, const Playback& p, const ages_warp_target* target,
                   const anim::Transform& world);

// The warped version of `motion` for an active modifier.
anim::Transform process(const Modifier& m, const Window& w, const anim::ClipView& clip, const anim::Space& space,
                        const anim::Transform& world, const Playback& p, const anim::Transform& motion);

}  // namespace warp
}  // namespace motion
}  // namespace ages

#endif
