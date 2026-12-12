// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>One cycle of a wave, played by a Wave Table Player.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Wave Table", fileName = "WaveTable")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class WaveTableAsset : ScriptableObject
    {
        public AnimationCurve shape = new AnimationCurve(new Keyframe(0f, 0f), new Keyframe(0.25f, 1f),
                                                         new Keyframe(0.75f, -1f), new Keyframe(1f, 0f));
        [Range(16, 4096)] public int resolution = 1024;

        public float[] Sample()
        {
            var samples = new float[Mathf.Max(1, resolution)];
            for (int i = 0; i < samples.Length; i++) samples[i] = shape.Evaluate(i / (float)samples.Length);
            return samples;
        }

        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] static readonly Dictionary<WaveTableAsset, uint> s_Ids = new Dictionary<WaveTableAsset, uint>();

        /// <summary>The library id of this asset, the same for every player.</summary>
        public uint Id
        {
            get
            {
                if (!s_Ids.TryGetValue(this, out var id)) s_Ids[this] = id = (uint)s_Ids.Count + 1u;
                return id;
            }
        }
    }
}
