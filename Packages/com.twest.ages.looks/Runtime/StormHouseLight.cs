// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Looks
{
    /// <summary>
    /// Marks a house, lamp or any lit object that the power grid feeds: its lights and glowing windows switch off
    /// in a power cut and come back in a wave from <see cref="StormLightsRestore"/>.
    /// </summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Storm Looks/House Light")]
    [Icon("Packages/com.twest.ages.looks/Editor/Icons/StormHouseLight.png")]
    [HelpURL("Packages/com.twest.ages.looks/Documentation~/index.md")]
    public sealed class StormHouseLight : MonoBehaviour
    {
        static readonly List<StormHouseLight> s_All = new List<StormHouseLight>();
        static readonly int s_Emission = Shader.PropertyToID("_EmissionColor");

        /// <summary>Every enabled house light.</summary>
        public static IReadOnlyList<StormHouseLight> All => s_All;
        /// <summary>Changes whenever a house light is added or removed.</summary>
        public static int Version { get; private set; }

        [Tooltip("Name of the street this belongs to. Houses on the same street come back together. Empty: grouped by distance (see Lights Restore).")]
        public string street;
        [Tooltip("Lights to switch. Empty: every Light under this object.")]
        public Light[] lights;
        [Tooltip("Glowing windows or lamp shells: their emission turns on and off with the power. The material must have Emission enabled.")]
        public Renderer[] glowRenderers;
        [Tooltip("Emission color of the glowing parts when the power is on (HDR).")]
        [ColorUsage(false, true)] public Color glowColor = new Color(1.6f, 1.15f, 0.7f);
        [SerializeField, HideInInspector] float[] _baseIntensity;

        MaterialPropertyBlock _block;
        float _level = 1f;

        /// <summary>0 = dark, 1 = fully lit.</summary>
        public float Level => _level;

        void OnEnable()
        {
            s_All.Add(this);
            Version++;
            Capture();
            SetLevel(_level);
        }

        void OnDisable()
        {
            s_All.Remove(this);
            Version++;
            if (_level != 1f) SetLevel(1f);
        }

        void Reset() => Capture();

        void Capture()
        {
            if (lights == null || lights.Length == 0) lights = GetComponentsInChildren<Light>(true);
            if (_baseIntensity == null || _baseIntensity.Length != lights.Length)
            {
                _baseIntensity = new float[lights.Length];
                for (int i = 0; i < lights.Length; i++) _baseIntensity[i] = lights[i] != null ? lights[i].intensity : 0f;
            }
        }

        /// <summary>Sets how lit the object is, 0 to 1.</summary>
        public void SetLevel(float level)
        {
            level = Mathf.Clamp01(level);
            _level = level;
            if (_baseIntensity == null) Capture();
            for (int i = 0; lights != null && i < lights.Length && i < _baseIntensity.Length; i++)
            {
                var l = lights[i];
                if (l == null) continue;
                bool on = level > 0.004f;
                if (l.enabled != on) l.enabled = on;
                if (on) l.intensity = _baseIntensity[i] * level;
            }
            if (glowRenderers != null && glowRenderers.Length > 0)
            {
                if (_block == null) _block = new MaterialPropertyBlock();
                var c = glowColor * level;
                for (int i = 0; i < glowRenderers.Length; i++)
                {
                    var r = glowRenderers[i];
                    if (r == null) continue;
                    r.GetPropertyBlock(_block);
                    _block.SetColor(s_Emission, c);
                    r.SetPropertyBlock(_block);
                }
            }
        }
    }
}
