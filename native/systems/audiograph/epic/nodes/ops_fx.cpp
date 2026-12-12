// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes (node registration)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: 5.9's node registration becomes one constant table of the effect
// ops (DESIGN section 2.4). The ops and their vertex data are in fx_*.cpp.
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {

namespace {

const OpDesc* const kOps[] = {
    &fx::g_op_filter_biquad,
    &fx::g_op_delay,
    &fx::g_op_delay_audio_time,
    &fx::g_op_reverb_plate,
    &fx::g_op_filter_ladder,
    &fx::g_op_filter_svf,
    &fx::g_op_filter_onepole_lp,
    &fx::g_op_filter_onepole_hp,
    &fx::g_op_filter_dynamic,
    &fx::g_op_band_split_mono_2,
    &fx::g_op_band_split_mono_3,
    &fx::g_op_band_split_mono_4,
    &fx::g_op_band_split_stereo_2,
    &fx::g_op_band_split_stereo_3,
    &fx::g_op_band_split_stereo_4,
    &fx::g_op_delay_stereo,
    &fx::g_op_delay_grain,
    &fx::g_op_delay_pitch_shift,
    &fx::g_op_reverb_diffuser,
    &fx::g_op_mod_flanger,
    &fx::g_op_mod_ring,
    &fx::g_op_compressor,
    &fx::g_op_limiter,
    &fx::g_op_envelope_follower,
    &fx::g_op_distort_bitcrusher,
    &fx::g_op_distort_waveshaper,
    &fx::g_op_fx_subharmonizer,
    &fx::g_op_stereo_ms_encode,
    &fx::g_op_stereo_ms_decode,
    &fx::g_op_spatial_stereo_pan,
    &fx::g_op_spatial_itd_pan,
};

const EnumDesc* const kEnums[] = {
    &fx::g_enum_biquad_filter_type,
    &fx::g_enum_band_splitter_filter_order,
    &fx::g_enum_envelope_peak_mode,
    &fx::g_enum_limiter_knee_mode,
    &fx::g_enum_dynamic_filter_type,
    &fx::g_enum_stereo_delay_mode,
    &fx::g_enum_grain_envelope,
    &fx::g_enum_wave_shaper_type,
    &fx::g_enum_panning_law,
};

} // namespace

const OpTable g_ops_fx = {kOps, sizeof kOps / sizeof kOps[0], 0, kEnums, sizeof kEnums / sizeof kEnums[0], 0};

} // namespace ag
} // namespace ages
