// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes (node registration)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: 5.9's node registration becomes constant descriptors, one definition
// per fx_*.cpp, listed in ops_fx.cpp.
#ifndef AGES_AG_FX_OPS_HPP
#define AGES_AG_FX_OPS_HPP

#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace fx {

extern const OpDesc g_op_filter_biquad;
extern const OpDesc g_op_delay;
extern const OpDesc g_op_delay_audio_time;
extern const OpDesc g_op_reverb_plate;
extern const OpDesc g_op_filter_ladder;
extern const OpDesc g_op_filter_svf;
extern const OpDesc g_op_filter_onepole_lp;
extern const OpDesc g_op_filter_onepole_hp;
extern const OpDesc g_op_filter_dynamic;
extern const OpDesc g_op_band_split_mono_2;
extern const OpDesc g_op_band_split_mono_3;
extern const OpDesc g_op_band_split_mono_4;
extern const OpDesc g_op_band_split_stereo_2;
extern const OpDesc g_op_band_split_stereo_3;
extern const OpDesc g_op_band_split_stereo_4;
extern const OpDesc g_op_delay_stereo;
extern const OpDesc g_op_delay_grain;
extern const OpDesc g_op_delay_pitch_shift;
extern const OpDesc g_op_reverb_diffuser;
extern const OpDesc g_op_mod_flanger;
extern const OpDesc g_op_mod_ring;
extern const OpDesc g_op_compressor;
extern const OpDesc g_op_limiter;
extern const OpDesc g_op_envelope_follower;
extern const OpDesc g_op_distort_bitcrusher;
extern const OpDesc g_op_distort_waveshaper;
extern const OpDesc g_op_fx_subharmonizer;
extern const OpDesc g_op_stereo_ms_encode;
extern const OpDesc g_op_stereo_ms_decode;
extern const OpDesc g_op_spatial_stereo_pan;
extern const OpDesc g_op_spatial_itd_pan;

extern const EnumDesc g_enum_biquad_filter_type;
extern const EnumDesc g_enum_band_splitter_filter_order;
extern const EnumDesc g_enum_envelope_peak_mode;
extern const EnumDesc g_enum_limiter_knee_mode;
extern const EnumDesc g_enum_dynamic_filter_type;
extern const EnumDesc g_enum_stereo_delay_mode;
extern const EnumDesc g_enum_grain_envelope;
extern const EnumDesc g_enum_wave_shaper_type;
extern const EnumDesc g_enum_panning_law;

} // namespace fx
} // namespace ag
} // namespace ages

#endif
