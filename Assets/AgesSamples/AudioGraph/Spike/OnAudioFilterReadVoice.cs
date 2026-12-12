// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Audiograph.Spike
{
    /// <summary>
    /// The other way to give an AudioSource a voice, measured by spike S0: the
    /// source plays a constant-one clip and this multiplies the voice into it.
    /// </summary>
    [RequireComponent(typeof(AudioSource))]
    public sealed class OnAudioFilterReadVoice : MonoBehaviour
    {
        public volatile int voice;

        unsafe void OnAudioFilterRead(float[] data, int channels)
        {
            int id = voice;
            if (id <= 0) return;
            fixed (float* p = data) AudioShim.ages_ag_shim_render_voice(id, p, data.Length / channels, channels);
        }
    }
}
