// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Threading;
using UnityEngine;

namespace Ages.Clips
{
    /// <summary>Sits on the AudioListener and hands the final mix to the ring. Added and removed by the recorder.</summary>
    [AddComponentMenu("")]
    [DisallowMultipleComponent]
    internal sealed class ClipAudioTap : MonoBehaviour
    {
        public AudioRing ring;
        /// <summary>Set when the game is quitting: the audio thread must not call into managed code while the runtime shuts down.</summary>
        public static volatile bool Quitting;

        void OnAudioFilterRead(float[] data, int channels)
        {
            if (Quitting) return;
            var r = ring;
            if (r != null) r.Write(data, channels);
        }
    }
}
