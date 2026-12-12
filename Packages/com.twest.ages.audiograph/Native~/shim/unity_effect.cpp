// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The mixer effect "AGES Graph Bus": adds every shim voice of its bus to the
// mixer group it sits on, in one library call. C++ only because Unity's plugin
// header is C++; no libstdc++ is used or linked.
#include <stdlib.h>
#include <string.h>

#include "AudioPluginInterface.h"
#include "ages_ag_shim.h"

namespace {

struct Effect {
    float bus;
};

UNITY_AUDIODSP_RESULT UNITY_AUDIODSP_CALLBACK create(UnityAudioEffectState* state)
{
    Effect* e = static_cast<Effect*>(calloc(1, sizeof(Effect)));
    if (!e) return UNITY_AUDIODSP_ERR_UNSUPPORTED;
    state->effectdata = e;
    return UNITY_AUDIODSP_OK;
}

UNITY_AUDIODSP_RESULT UNITY_AUDIODSP_CALLBACK release(UnityAudioEffectState* state)
{
    free(state->effectdata);
    state->effectdata = nullptr;
    return UNITY_AUDIODSP_OK;
}

UNITY_AUDIODSP_RESULT UNITY_AUDIODSP_CALLBACK process(UnityAudioEffectState* state, float* in, float* out,
                                                      unsigned int length, int in_channels, int out_channels)
{
    for (unsigned int i = 0; i < length; ++i)
        for (int c = 0; c < out_channels; ++c)
            out[i * out_channels + c] = c < in_channels ? in[i * in_channels + c] : 0.0f;
    // Paused: the voices keep their place.
    if (state->flags & UnityAudioEffectStateFlags_IsPaused) return UNITY_AUDIODSP_OK;
    const Effect* e = static_cast<const Effect*>(state->effectdata);
    ages_ag_shim_render_bus(static_cast<int32_t>(e->bus), out, static_cast<int32_t>(length), out_channels);
    return UNITY_AUDIODSP_OK;
}

UNITY_AUDIODSP_RESULT UNITY_AUDIODSP_CALLBACK set_parameter(UnityAudioEffectState* state, int index, float value)
{
    if (index != 0 || !(value >= 0.0f && value < AGES_AG_SHIM_MAX_BUSES)) return UNITY_AUDIODSP_ERR_UNSUPPORTED;
    static_cast<Effect*>(state->effectdata)->bus = value;
    return UNITY_AUDIODSP_OK;
}

UNITY_AUDIODSP_RESULT UNITY_AUDIODSP_CALLBACK get_parameter(UnityAudioEffectState* state, int index, float* value,
                                                            char* value_text)
{
    if (index != 0) return UNITY_AUDIODSP_ERR_UNSUPPORTED;
    if (value) *value = static_cast<const Effect*>(state->effectdata)->bus;
    if (value_text) value_text[0] = 0;
    return UNITY_AUDIODSP_OK;
}

UnityAudioParameterDefinition parameters[1];
UnityAudioEffectDefinition definition;
UnityAudioEffectDefinition* definitions[1] = { &definition };

} // namespace

extern "C" UNITY_AUDIODSP_EXPORT_API int AUDIO_CALLING_CONVENTION
UnityGetAudioEffectDefinitions(UnityAudioEffectDefinition*** out)
{
    UnityAudioParameterDefinition& p = parameters[0];
    memcpy(p.name, "Bus", 4);
    p.description = "Which bus of graph voices this effect plays";
    p.min = 0.0f;
    p.max = static_cast<float>(AGES_AG_SHIM_MAX_BUSES - 1);
    p.defaultval = 0.0f;
    p.displayscale = 1.0f;
    p.displayexponent = 1.0f;

    definition.structsize = sizeof definition;
    definition.paramstructsize = sizeof p;
    definition.apiversion = UNITY_AUDIO_PLUGIN_API_VERSION;
    definition.pluginversion = 0x010000;
    definition.channels = 0;
    definition.numparameters = 1;
    memcpy(definition.name, "AGES Graph Bus", 15);
    definition.create = create;
    definition.release = release;
    definition.process = process;
    definition.paramdefs = parameters;
    definition.setfloatparameter = set_parameter;
    definition.getfloatparameter = get_parameter;

    *out = definitions;
    return 1;
}
