// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes (node registration)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: 5.9's node registration becomes constant op tables, one array per
// source family, listed in ops_gen.cpp.
#ifndef AGES_AG_GEN_OPS_HPP
#define AGES_AG_GEN_OPS_HPP

#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace gen {

extern const OpDesc g_osc_ops[5];      // gen_osc.cpp
extern const OpDesc g_env_ops[4];      // gen_env.cpp
extern const OpDesc g_math_ops[20];    // gen_math.cpp
extern const OpDesc g_mixer_ops[14];   // gen_mix.cpp
extern const OpDesc g_wave_ops[5];     // gen_wave.cpp
extern const OpDesc g_trigger_ops[82]; // gen_trigger.cpp
extern const OpDesc g_random_ops[4];   // gen_random.cpp
extern const OpDesc g_range_ops[16];   // gen_range.cpp
extern const OpDesc g_convert_ops[16]; // gen_convert.cpp
extern const OpDesc g_array_ops[40];   // gen_array.cpp
extern const OpDesc g_music_ops[2];    // gen_music.cpp
extern const OpDesc g_control_ops[21]; // gen_control.cpp
extern const OpDesc g_noise_ops[4];    // gen_noise.cpp
extern const OpDesc g_synth_ops[3];    // gen_synth.cpp

extern const EnumDesc g_osc_enums[5];     // gen_osc.cpp
extern const EnumDesc g_trigger_enums[2]; // gen_trigger.cpp
extern const EnumDesc g_music_enums[1];   // gen_music.cpp
extern const EnumDesc g_noise_enums[2];   // gen_noise.cpp

} // namespace gen
} // namespace ag
} // namespace ages

#endif
