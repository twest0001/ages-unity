// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sky;
using Ages.Sky.Components;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>Moves the volumetric clouds with the storm: coverage, density and how fast they drift with the wind.</summary>
    [AddComponentMenu("AGES/Storm Director/Storm Sky Driver")]
    [Icon("Packages/com.twest.ages.storm/Editor/Icons/StormSkyDriver.png")]
    [HelpURL("Packages/com.twest.ages.storm/Documentation~/index.md")]
    public sealed class StormSkyDriver : StormDriver
    {
        [Tooltip("The cloud layer to drive. Empty: the first volumetric clouds component in the scene.")]
        public AgesVolumetricClouds clouds;
        [Range(0f, 1f), Tooltip("How much of the storm's cloud coverage is used: 0 leaves the clouds as authored.")]
        public float influence = 1f;
        [Min(0f), Tooltip("Cloud drift in meters per second for each meter per second of wind.")]
        public float cloudDriftPerWind = 0.9f;

        AgesVolumetricClouds _target;
        bool _saved;
        float _baseCoverage, _baseDensity;
        Vector3 _baseWind;
        float _sentCoverage = -1f, _sentDensity = -1f;
        Vector3 _sentWind;

        AgesVolumetricClouds Target => _target != null ? _target : (_target = clouds != null ? clouds : SkyRegistry<AgesVolumetricClouds>.First);

        protected override void Apply(in StormState s)
        {
            var c = Target;
            if (c == null || !c.EnsureDefaults()) return;
            var m = c.settings.model;
            if (!_saved)
            {
                _baseCoverage = m.coverage; _baseDensity = m.densityPerM; _baseWind = m.windVelocityMPerS;
                _saved = true;
            }
            float cover = Mathf.Lerp(_baseCoverage, s.Values.cloudCoverage, influence);
            float dens = _baseDensity * Mathf.Lerp(1f, s.Values.cloudDensity, influence);
            var yaw = Quaternion.Euler(0f, s.Values.windDirectionDeg, 0f);
            var wind = Vector3.Lerp(_baseWind, yaw * Vector3.forward * (s.Values.windSpeed * cloudDriftPerWind), influence);
            // Send to the library only when something visibly moved.
            if (Mathf.Abs(cover - _sentCoverage) < 0.002f && Mathf.Abs(dens - _sentDensity) < _baseDensity * 0.004f && (wind - _sentWind).sqrMagnitude < 0.04f) return;
            m.coverage = cover; m.densityPerM = dens; m.windVelocityMPerS = wind;
            _sentCoverage = cover; _sentDensity = dens; _sentWind = wind;
            c.MarkDirty();
        }

        protected override void Restore()
        {
            if (!_saved) return;
            var c = Target;
            if (c != null)
            {
                var m = c.settings.model;
                m.coverage = _baseCoverage; m.densityPerM = _baseDensity; m.windVelocityMPerS = _baseWind;
                c.MarkDirty();
            }
            _saved = false;
            _sentCoverage = -1f; _sentDensity = -1f;
        }
    }
}
