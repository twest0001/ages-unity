// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky.Components
{
    /// <summary>
    /// Makes a directional light the sky's sun or moon. The sky takes its direction
    /// from the transform; the light takes its colour and intensity from the
    /// atmosphere, so surfaces and sky agree.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent, RequireComponent(typeof(Light))]
    [AddComponentMenu("AGES/Sky/Sky Light (Sun or Moon)")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesSkyLight.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    public sealed class AgesSkyLight : SkyBehaviour
    {
        [Tooltip("0 = sun, 1 = moon or a second sun.")]
        [Range(0, 1)] public int index;

        [Tooltip("Set the light's colour and intensity from the atmosphere.")]
        public bool driveLight = true;

        public SkyLightSettings settings = new SkyLightSettings();

        Light _light;
        Color _savedColor;
        float _savedIntensity;
        bool _savedTemperature, _saved;

        public Light Light => _light != null ? _light : (_light = GetComponent<Light>());

        /// <summary>Unit vector from the ground toward the light.</summary>
        public Vector3 DirectionToLight => -transform.forward;

        protected override bool LoadDefaults() => SkySystem.Defaults(settings);

        void OnEnable()
        {
            EnsureDefaults();
            Save();
            SkyRegistry<AgesSkyLight>.Add(this);
            MarkDirty();
        }

        void OnDisable()
        {
            SkyRegistry<AgesSkyLight>.Remove(this);
            Restore();
        }

        void Save()
        {
            if (_saved || Light == null) return;
            _savedColor = Light.color;
            _savedIntensity = Light.intensity;
            _savedTemperature = Light.useColorTemperature;
            _saved = true;
        }

        void Restore()
        {
            if (!_saved || Light == null || !driveLight) return;
            Light.color = _savedColor;
            Light.intensity = _savedIntensity;
            Light.useColorTemperature = _savedTemperature;
            _saved = false;
        }

        /// <summary><paramref name="linear"/> is the light a surface facing it should receive, in URP's units.</summary>
        internal void Apply(Color linear)
        {
            if (!driveLight || Light == null) return;
            Save();
            float max = Mathf.Max(linear.r, linear.g, linear.b);
            if (Light.useColorTemperature) Light.useColorTemperature = false;
            if (max > 1e-6f)
            {
                var c = new Color(linear.r / max, linear.g / max, linear.b / max, 1f).gamma;
                if (Light.color != c) Light.color = c;
            }
            else max = 0f;
            if (!Mathf.Approximately(Light.intensity, max)) Light.intensity = max;
        }
    }
}
