// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>
    /// Lightning flashes and thunder from the director's strikes. Each strike flickers a directional flash light
    /// from the direction of the strike and, later, plays thunder: distance divided by 343 m/s after the flash.
    /// </summary>
    [AddComponentMenu("AGES/Storm Director/Storm Lightning Driver")]
    [Icon("Packages/com.twest.ages.storm/Editor/Icons/StormLightningDriver.png")]
    [HelpURL("Packages/com.twest.ages.storm/Documentation~/index.md")]
    public sealed class StormLightningDriver : StormDriver
    {
        [Tooltip("The light that flashes. Empty: a directional flash light is made under this object.")]
        public Light flashLight;
        [Min(0f), Tooltip("Flash light intensity at the strongest strike, in the render pipeline's units.")]
        public float peakIntensity = 6f;
        [Tooltip("Color of the flash.")]
        public Color flashColor = new Color(0.75f, 0.83f, 1f);
        [Tooltip("Optional: where thunder plays. Empty: no thunder sound.")]
        public AudioSource thunderSource;
        [Tooltip("Thunder sounds; one is picked by the seeded schedule's strike.")]
        public AudioClip[] thunderClips;
        [Range(0f, 1f), Tooltip("Thunder volume at the closest strike; farther strikes are quieter.")]
        public float thunderVolume = 1f;
        [Min(0.1f), Tooltip("Scales the gap between flash and thunder: 1 is real, lower is more game-friendly.")]
        public float thunderDelayScale = 1f;

        /// <summary>Raised at the start of each flash (game code can shake the camera, flicker lamps, ...).</summary>
        public event Action<StormStrike> Flashed;

        struct Pulse { public float start; public float peak; }
        const int MaxPulses = 12;
        readonly Pulse[] _pulses = new Pulse[MaxPulses];
        int _count;
        Light _light;
        bool _madeLight;
        readonly System.Collections.Generic.List<(float at, StormStrike strike)> _thunderQueue = new System.Collections.Generic.List<(float, StormStrike)>();

        protected override void Subscribe(StormDirector d) { d.Strike += OnStrike; }
        protected override void Unsubscribe(StormDirector d) { d.Strike -= OnStrike; }

        Light Light
        {
            get
            {
                if (_light != null) return _light;
                _light = flashLight;
                if (_light == null)
                {
                    var t = transform.Find("Storm Flash");
                    var go = t != null ? t.gameObject : new GameObject("Storm Flash") { hideFlags = HideFlags.HideAndDontSave };
                    go.transform.SetParent(transform, false);
                    _light = go.TryGetComponent<Light>(out var existing) ? existing : go.AddComponent<Light>();
                    _madeLight = true;
                    _light.type = LightType.Directional;
                    _light.shadows = LightShadows.None;
                }
                _light.color = flashColor;
                _light.intensity = 0f;
                return _light;
            }
        }

        protected override void OnDisable()
        {
            base.OnDisable();
            DropMadeLight();
            _count = 0;
        }

        void OnStrike(StormStrike s) => TriggerStrike(s);

        /// <summary>Flashes (and later thunders) for one strike. The director calls this; tools and tests may too.</summary>
        public void TriggerStrike(StormStrike s)
        {
            if (Bound == null || !Bound.Applying) return;
            // One to three flickers, each sharp: 70 ms rise, 120 ms fall (set in OnFrame).
            float now = Time.realtimeSinceStartup;
            float t = 0f;
            for (int i = 0; i < s.Flashes && _count < MaxPulses; i++)
            {
                _pulses[_count++] = new Pulse { start = now + t, peak = s.Intensity * (i == 0 ? 1f : 0.75f) };
                t += 0.14f + 0.05f * i;
            }
            var l = Light;
            var dir = s.DirectionFromCamera;
            var toStrike = new Vector3(dir.x, 0.45f, dir.z).normalized;
            l.transform.rotation = Quaternion.LookRotation(-toStrike);
            float falloff = Mathf.Lerp(1f, 0.35f, Mathf.InverseLerp(500f, 6000f, s.DistanceM));
            _strength = falloff;
            if (thunderSource != null && thunderClips != null && thunderClips.Length > 0)
                _thunderQueue.Add((now + s.ThunderDelay * thunderDelayScale, s));
            Flashed?.Invoke(s);
        }

        float _strength = 1f;

        protected override void Apply(in StormState state) { /* flashes come from strikes */ }

        protected override void OnFrame(float dt)
        {
            float now = Time.realtimeSinceStartup;
            float level = 0f;
            for (int i = _count - 1; i >= 0; i--)
            {
                float u = now - _pulses[i].start;
                float v;
                if (u < 0f) continue;
                if (u < 0.07f) v = u / 0.07f;
                else if (u < 0.19f) { float x = (u - 0.07f) / 0.12f; v = 1f - x * x; }
                else { _pulses[i] = _pulses[--_count]; continue; }
                level = Mathf.Max(level, v * _pulses[i].peak);
            }
            if (_light != null || _count > 0)
            {
                var l = Light;
                l.intensity = level * peakIntensity * _strength;
                l.enabled = level > 0.001f;
            }
            for (int i = _thunderQueue.Count - 1; i >= 0; i--)
            {
                if (_thunderQueue[i].at > now) continue;
                var s = _thunderQueue[i].strike;
                _thunderQueue.RemoveAt(i);
                var clip = thunderClips[(int)((uint)Mathf.FloorToInt(s.Time * 1000f + s.AzimuthDeg) % (uint)thunderClips.Length)];
                float vol = thunderVolume * Mathf.Lerp(1f, 0.25f, Mathf.InverseLerp(500f, 6000f, s.DistanceM));
                thunderSource.PlayOneShot(clip, vol);
            }
        }

        protected override void Restore()
        {
            _count = 0;
            _thunderQueue.Clear();
            if (_light != null) { _light.intensity = 0f; _light.enabled = false; }
            DropMadeLight();
        }

        void DropMadeLight()
        {
            if (_madeLight && _light != null) { if (Application.isPlaying) Destroy(_light.gameObject); else DestroyImmediate(_light.gameObject); }
            _light = null; _madeLight = false;
        }
    }
}
