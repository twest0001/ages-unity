// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes (node registration)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: 5.9's node registration becomes one constant table of the generator,
// control and player ops.
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {

namespace {

template <uint32_t N>
constexpr uint32_t size_of(const OpDesc (&)[N])
{
    return N;
}

constexpr uint32_t kCount = size_of(gen::g_osc_ops) + size_of(gen::g_env_ops) + size_of(gen::g_math_ops) +
                            size_of(gen::g_mixer_ops) + size_of(gen::g_wave_ops) + size_of(gen::g_trigger_ops) +
                            size_of(gen::g_random_ops) + size_of(gen::g_range_ops) +
                            size_of(gen::g_convert_ops) + size_of(gen::g_array_ops) +
                            size_of(gen::g_music_ops) + size_of(gen::g_control_ops) + size_of(gen::g_noise_ops) +
                            size_of(gen::g_synth_ops);

struct Pointers {
    const OpDesc* ops[kCount];
};

template <uint32_t N>
constexpr void append(Pointers& table, uint32_t& at, const OpDesc (&family)[N])
{
    for (uint32_t i = 0; i < N; ++i) table.ops[at++] = &family[i];
}

constexpr Pointers make_pointers()
{
    Pointers table{};
    uint32_t at = 0;
    append(table, at, gen::g_osc_ops);
    append(table, at, gen::g_env_ops);
    append(table, at, gen::g_math_ops);
    append(table, at, gen::g_mixer_ops);
    append(table, at, gen::g_wave_ops);
    append(table, at, gen::g_trigger_ops);
    append(table, at, gen::g_random_ops);
    append(table, at, gen::g_range_ops);
    append(table, at, gen::g_convert_ops);
    append(table, at, gen::g_array_ops);
    append(table, at, gen::g_music_ops);
    append(table, at, gen::g_control_ops);
    append(table, at, gen::g_noise_ops);
    append(table, at, gen::g_synth_ops);
    return table;
}

constexpr Pointers kPointers = make_pointers();

constexpr const EnumDesc* kEnums[] = {&gen::g_osc_enums[0], &gen::g_osc_enums[1], &gen::g_osc_enums[2],
                                      &gen::g_osc_enums[3], &gen::g_osc_enums[4], &gen::g_trigger_enums[0],
                                      &gen::g_trigger_enums[1], &gen::g_music_enums[0], &gen::g_noise_enums[0],
                                      &gen::g_noise_enums[1]};
static_assert(sizeof kEnums / sizeof kEnums[0] ==
                  sizeof gen::g_osc_enums / sizeof gen::g_osc_enums[0] +
                      sizeof gen::g_trigger_enums / sizeof gen::g_trigger_enums[0] +
                      sizeof gen::g_music_enums / sizeof gen::g_music_enums[0] +
                      sizeof gen::g_noise_enums / sizeof gen::g_noise_enums[0],
              "every enum listed");

} // namespace

const OpTable g_ops_gen = {kPointers.ops, kCount, 0, kEnums, sizeof kEnums / sizeof kEnums[0], 0};

} // namespace ag
} // namespace ages
