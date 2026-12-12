// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Wind;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>
    /// Sets the global wind from the storm: speed, direction, and stronger turbulence in gusts.
    /// Also points an optional <see cref="WindZone"/> and any wind sources you list the same way.
    /// </summary>
    [AddComponentMenu("AGES/Storm Director/Storm Wind Driver")]
    [Icon("Packages/com.twest.ages.storm/Editor/Icons/StormWindDriver.png")]
    [HelpURL("Packages/com.twest.ages.storm/Documentation~/index.md")]
    public sealed class StormWindDriver : StormDriver
    {
        [Tooltip("The wind world to drive. Empty: the main wind world in the scene.")]
        public WindWorld world;
        [Tooltip("Directional wind sources that follow the storm's wind: strength follows the gust.")]
        public WindSource[] sources;
        [Tooltip("Unity's own wind zone (for trees and particles), if you use one.")]
        public WindZone unityWindZone;
        [Min(0f), Tooltip("Foliage sway amplitude at 20 m/s wind.")]
        public float amplitudeAtGale = 2.2f;
        [Min(0f), Tooltip("Foliage turbulence at 20 m/s wind.")]
        public float turbulenceAtGale = 2.4f;
        [Min(0f), Tooltip("Limit on how fast the wind world's speed may change while the storm drives it, in m/s per second. 0: no limit, so the wind follows the storm's gusts and jumps exactly when the storm is scrubbed. The storm's own speed is already smooth.")]
        public float speedChangeRate = 0f;

        struct Saved { public float speed, amplitude, turbulence, changeRate; public Quaternion rotation; }
        Saved _world;
        bool _hasWorld;
        float[] _sourceStrength, _sourceSpeed;
        Quaternion[] _sourceRotation;
        float _zoneMain, _zoneTurbulence;
        Quaternion _zoneRotation;
        bool _hasZone, _hasSources;
        WindWorld _w;

        WindWorld World => _w != null ? _w : (_w = world != null ? world : WindWorld.Main);

        protected override void Apply(in StormState s)
        {
            float speed = s.Values.windSpeed;
            float gale = Mathf.Clamp01(speed / 20f);
            var rot = Quaternion.Euler(0f, s.Values.windDirectionDeg, 0f);
            var w = World;
            if (w != null)
            {
                if (!_hasWorld) { _world = new Saved { speed = w.speed, amplitude = w.amplitude, turbulence = w.turbulence, changeRate = w.speedChangeRate, rotation = w.transform.rotation }; _hasWorld = true; }
                w.speed = speed;
                w.speedChangeRate = speedChangeRate;
                w.amplitude = Mathf.Lerp(0.5f, amplitudeAtGale, gale) * (1f + 0.3f * s.GustEnvelope);
                w.turbulence = Mathf.Lerp(0.5f, turbulenceAtGale, gale) * (1f + 0.5f * s.GustEnvelope);
                w.transform.rotation = rot;
            }
            if (sources != null && sources.Length > 0)
            {
                if (!_hasSources) SaveSources();
                float ratio = s.SteadyWindSpeed > 0.01f ? speed / s.SteadyWindSpeed : 1f;
                for (int i = 0; i < sources.Length; i++)
                {
                    var src = sources[i];
                    if (src == null) continue;
                    src.speed = speed;
                    src.strength = _sourceStrength[i] * Mathf.Max(0.2f, gale * 1.5f) * ratio;
                    if (src.type == WindSource.SourceType.Directional) src.transform.rotation = rot;
                }
            }
            if (unityWindZone != null)
            {
                if (!_hasZone) { _zoneMain = unityWindZone.windMain; _zoneTurbulence = unityWindZone.windTurbulence; _zoneRotation = unityWindZone.transform.rotation; _hasZone = true; }
                unityWindZone.windMain = speed * 0.1f;
                unityWindZone.windTurbulence = Mathf.Lerp(0.2f, 1.5f, gale) * (1f + 0.5f * s.GustEnvelope);
                unityWindZone.transform.rotation = rot;
            }
        }

        void SaveSources()
        {
            _sourceStrength = new float[sources.Length];
            _sourceSpeed = new float[sources.Length];
            _sourceRotation = new Quaternion[sources.Length];
            for (int i = 0; i < sources.Length; i++)
            {
                if (sources[i] == null) continue;
                _sourceStrength[i] = sources[i].strength; _sourceSpeed[i] = sources[i].speed; _sourceRotation[i] = sources[i].transform.rotation;
            }
            _hasSources = true;
        }

        protected override void Restore()
        {
            var w = World;
            if (_hasWorld && w != null) { w.speed = _world.speed; w.amplitude = _world.amplitude; w.turbulence = _world.turbulence; w.speedChangeRate = _world.changeRate; w.transform.rotation = _world.rotation; }
            _hasWorld = false;
            if (_hasSources)
            {
                for (int i = 0; i < sources.Length && i < _sourceStrength.Length; i++)
                {
                    if (sources[i] == null) continue;
                    sources[i].strength = _sourceStrength[i]; sources[i].speed = _sourceSpeed[i]; sources[i].transform.rotation = _sourceRotation[i];
                }
                _hasSources = false;
            }
            if (_hasZone && unityWindZone != null) { unityWindZone.windMain = _zoneMain; unityWindZone.windTurbulence = _zoneTurbulence; unityWindZone.transform.rotation = _zoneRotation; }
            _hasZone = false;
        }
    }
}
