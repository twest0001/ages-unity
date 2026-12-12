// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Volumetrics
{
    /// <summary>Places a sparse volume in the scene.</summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Volumetrics/Sparse Volume")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.volume/Editor/Icons/AgesVolumeComponent.png")]
    public sealed class AgesSparseVolume : MonoBehaviour
    {
        static readonly List<AgesSparseVolume> s_Active = new List<AgesSparseVolume>();
        public static IReadOnlyList<AgesSparseVolume> Active => s_Active;

        [Tooltip("Sparse volume asset that holds the density and temperature frames to render.")]
        public AgesSparseVolumeAsset asset;

        [Header("Medium")]
        [Tooltip("Extinction per meter where density is 1."), Min(0)] public float densityScale = 4f;
        [Tooltip("Color of the medium that scatters light.")]
        public Color albedo = new Color(0.8f, 0.8f, 0.8f, 1f);
        [Tooltip("Henyey-Greenstein anisotropy."), Range(-0.99f, 0.99f)] public float phaseG = 0.2f;

        [Header("Emission")]
        [Min(0)] public float emissionScale;
        [Tooltip("Color of the light the medium emits where it is hot.")]
        public Color emissionColor = new Color(1f, 0.45f, 0.1f, 1f);
        [Tooltip("kelvin = temperature * scale + bias")] public float temperatureScale = 3000f;
        [Tooltip("Value added to the temperature before it is turned into kelvin.")]
        public float temperatureBias;

        [Header("Playback")]
        [Min(0)] public float frame;
        [Tooltip("Frames per second while playing; 0 holds the frame.")] public float playRate;
        [Tooltip("Repeat the frames when playback reaches the end.")]
        public bool loop = true;

        [Header("Rendering")]
        [Tooltip("Cast shadows from the volume.")]
        public bool castShadows = true;
        [Tooltip("Multiplies the quality step size."), Min(0.1f)] public float stepScale = 1f;
        [Tooltip("Higher wins streaming and the instance cap.")] public int priority;

        void OnEnable() => s_Active.Add(this);
        void OnDisable() => s_Active.Remove(this);

        void Update()
        {
            if (Application.isPlaying) frame += playRate * Time.deltaTime;
            if (asset != null && !loop) frame = Mathf.Min(frame, Mathf.Max(0, asset.FrameCount - 1));
        }

        void OnDrawGizmosSelected()
        {
            if (asset == null || !asset.IsCooked) return;
            var b = asset.LocalBounds;
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.color = new Color(0.4f, 0.8f, 1f, 0.9f);
            Gizmos.DrawWireCube(b.center, b.size);
        }

        /// <summary>The native description of this instance (host units are metres).</summary>
        internal unsafe AgesVolumeInstanceDesc ToNative()
        {
            var t = transform;
            var q = t.rotation;
            var p = t.position;
            var s = t.lossyScale;
            var d = new AgesVolumeInstanceDesc
            {
                size = (uint)sizeof(AgesVolumeInstanceDesc),
                version = AgesVolumeH.AGES_VOLUME_INSTANCE_DESC_VERSION,
                asset_id = asset.AssetId,
                transform = new AgesTransform
                {
                    rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                    pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                    scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
                },
                density_scale = densityScale,
                emission_scale = emissionScale,
                phase_g = phaseG,
                frame = frame,
                temperature_scale = temperatureScale,
                temperature_bias = temperatureBias,
                step_scale = stepScale,
                priority = priority,
                flags = AgesVolumeH.AGES_VOLUME_INSTANCE_VISIBLE
                    | (castShadows ? AgesVolumeH.AGES_VOLUME_INSTANCE_CAST_SHADOWS : 0u)
                    | (loop ? AgesVolumeH.AGES_VOLUME_INSTANCE_FRAME_LOOP : 0u),
            };
            var a = albedo.linear;
            var e = emissionColor.linear;
            d.albedo[0] = a.r; d.albedo[1] = a.g; d.albedo[2] = a.b;
            d.emission_color[0] = e.r; d.emission_color[1] = e.g; d.emission_color[2] = e.b;
            return d;
        }
    }
}
