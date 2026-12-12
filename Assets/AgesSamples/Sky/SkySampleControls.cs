// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sky;
using Ages.Sky.Components;
using AgesSkyAtmosphere = Ages.Sky.Components.AgesSkyAtmosphere;
using UnityEngine;

namespace AgesSkySample
{
    /// <summary>The sample's on-screen controls: time of day, looks and the fog volume.</summary>
    public sealed class SkySampleControls : MonoBehaviour
    {
        public Light sun;
        public AgesLocalFogVolume fogVolume;
        [Range(0f, 24f)] public float hours = 9f;
        public float latitude = 45f;
        public bool animate;

        static readonly string[] s_Looks = { "Earth clear", "Earth hazy", "Mars-like", "Foggy valley" };
        int _look = -1;

        void Update()
        {
            if (animate) hours = Mathf.Repeat(hours + Time.deltaTime, 24f);
            if (sun == null) return;
            // An equinox day, +Z north, +X east.
            float h = (hours - 12f) * 15f * Mathf.Deg2Rad, lat = latitude * Mathf.Deg2Rad;
            var toSun = new Vector3(-Mathf.Sin(h), Mathf.Cos(lat) * Mathf.Cos(h), -Mathf.Sin(lat) * Mathf.Cos(h));
            sun.transform.rotation = Quaternion.LookRotation(-toSun.normalized);
        }

        void OnGUI()
        {
            GUILayout.BeginArea(new Rect(12, 12, 300, 220), GUI.skin.box);
            GUILayout.Label($"Time of day {(int)hours:00}:{(int)(hours % 1f * 60f):00}");
            hours = GUILayout.HorizontalSlider(hours, 0f, 24f);
            animate = GUILayout.Toggle(animate, "Animate (1 hour per second)");
            GUILayout.Space(8);
            GUILayout.Label("Look (atmosphere, fog and cloud layer)");
            int picked = GUILayout.SelectionGrid(_look, s_Looks, 2);
            if (picked != _look) Apply(picked);
            GUILayout.Space(8);
            if (fogVolume != null)
                fogVolume.gameObject.SetActive(GUILayout.Toggle(fogVolume.gameObject.activeSelf, "Local fog volume"));
            GUILayout.EndArea();
        }

        void Apply(int look)
        {
            _look = look;
            var a = SkyRegistry<AgesSkyAtmosphere>.First;
            var f = SkyRegistry<AgesHeightFog>.First;
            var c = SkyRegistry<AgesVolumetricClouds>.First;
            if (a == null || f == null) return;
            var clouds = c != null ? c.settings : new SkyCloudSettings();
            if (!SkyPresets.Fill((SkyPresetKind)look, a.settings, f.settings, clouds)) return;
            a.MarkInitialised();
            f.MarkInitialised();
            if (c != null) c.MarkInitialised();
        }
    }
}
