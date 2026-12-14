// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sky;
using Ages.Sky.Components;
using Ages.Storm;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using SkyAtmosphere = Ages.Sky.Components.AgesSkyAtmosphere;
using SkyFog = Ages.Sky.Components.AgesHeightFog;
using SkyLightComponent = Ages.Sky.Components.AgesSkyLight;
using SkyClouds = Ages.Sky.Components.AgesVolumetricClouds;

namespace Ages.Looks
{
    /// <summary>
    /// Blends the looks of a <see cref="LookSet"/> as the storm moves from phase to phase and applies the result:
    /// sun, sky, clouds and fog on the AGES sky components, and exposure, grade, vignette and bloom through a
    /// global URP volume it owns. Everything is put back when the storm preview or the component stops.
    /// </summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Storm Looks/Look Blender")]
    [Icon("Packages/com.twest.ages.looks/Editor/Icons/LookBlender.png")]
    [HelpURL("Packages/com.twest.ages.looks/Documentation~/index.md")]
    public sealed class LookBlender : MonoBehaviour
    {
        [Tooltip("The director to follow. Empty: the first Storm Director in the scene.")]
        public StormDirector director;
        [Tooltip("The looks, one for each kind of phase.")]
        public LookSet looks;
        [Tooltip("Apply the sun, sky, cloud and fog parts of the look to the AGES sky.")]
        public bool driveSky = true;
        [Tooltip("Apply exposure, color grade, vignette and bloom with a global URP volume.")]
        public bool drivePost = true;
        [Min(0f), Tooltip("Priority of the post-processing volume; higher wins over your own volumes.")]
        public float volumePriority = 100f;
        [Range(0f, 1f), Tooltip("How strongly looks apply: 0 shows the scene as authored, 1 shows the full look.")]
        public float strength = 1f;

        StormDirector _bound;
        bool _applied;
        LookValues _last;
        bool _hasLast;
        float _lookup;

        // Saved scene values.
        bool _saved;
        SkyLightComponent _sun; float _sunLux; Color _sunColor; Quaternion _sunRotation;
        SkyAtmosphere _atmosphere; Color _atmosphereFactor;
        SkyFog _fog; float _fogDensity; Color _fogColor;
        SkyClouds _clouds; Color _cloudAlbedo;

        // Post volume.
        GameObject _volumeObject;
        Volume _volume;
        VolumeProfile _profile;
        ColorAdjustments _grade;
        WhiteBalance _white;
        Vignette _vignette;
        Bloom _bloom;

        /// <summary>The blended look applied last, for tests and tools.</summary>
        public LookValues Current => _last;

        void OnEnable() => Bind(director != null ? director : StormDirector.Active);

        void OnDisable()
        {
            Unbind();
            Restore();
        }

        void Bind(StormDirector d)
        {
            if (d == _bound) return;
            Unbind();
            _bound = d;
            if (d == null) return;
            d.Evaluated += OnEvaluated;
            d.PreviewEnded += Restore;
            if (d.Applying) OnEvaluated(d.State);
        }

        void Unbind()
        {
            if (_bound == null) return;
            _bound.Evaluated -= OnEvaluated;
            _bound.PreviewEnded -= Restore;
            _bound = null;
        }

        void Update()
        {
            var want = director != null ? director : StormDirector.Active;
            if (want != _bound && Time.realtimeSinceStartup >= _lookup)
            {
                _lookup = Time.realtimeSinceStartup + 1f;
                Bind(want);
            }
        }

        void OnEvaluated(StormState s)
        {
            if (_bound == null || !_bound.Applying || looks == null) return;
            if (driveSky) Save();
            float elev = 45f, az = 150f;
            if (_sun != null)
            {
                var d = -(_sunRotation * Vector3.forward);
                elev = Mathf.Asin(Mathf.Clamp(d.y, -1f, 1f)) * Mathf.Rad2Deg;
                az = Mathf.Atan2(d.x, d.z) * Mathf.Rad2Deg;
            }
            var v = LookValues.Lerp(LookValues.Neutral, looks.Blend(s, elev, az), strength);
            // Lerp from neutral drags the angle toward 45 degrees; keep the blended angle itself.
            var full = looks.Blend(s, elev, az);
            v.sunElevationDeg = Mathf.Lerp(elev, full.sunElevationDeg, strength);
            v.sunAzimuthDeg = Mathf.LerpAngle(az, full.sunAzimuthDeg, strength);
            v.overrideSunAngle = full.overrideSunAngle && strength > 0.001f;
            Apply(v);
        }

        /// <summary>Applies a look directly (a tool preview, a menu, a cutscene).</summary>
        public void Apply(in LookValues v)
        {
            if (_hasLast && _last.Approximately(v)) return;
            _last = v;
            _hasLast = true;
            _applied = true;
            if (driveSky) ApplySky(v);
            if (drivePost) ApplyPost(v);
        }

        void Save()
        {
            if (_saved) return;
            _sun = SkyRegistry<SkyLightComponent>.First;
            if (_sun != null && _sun.EnsureDefaults()) { _sunLux = _sun.settings.illuminanceLux; _sunColor = _sun.settings.color; _sunRotation = _sun.transform.rotation; }
            else _sun = null;
            _atmosphere = SkyRegistry<SkyAtmosphere>.First;
            if (_atmosphere != null && _atmosphere.EnsureDefaults()) _atmosphereFactor = _atmosphere.settings.skyLuminanceFactor; else _atmosphere = null;
            _fog = SkyRegistry<SkyFog>.First;
            if (_fog != null && _fog.EnsureDefaults()) { _fogDensity = _fog.settings.densityPerM; _fogColor = _fog.settings.inscatteringLuminance; } else _fog = null;
            _clouds = SkyRegistry<SkyClouds>.First;
            if (_clouds != null && _clouds.EnsureDefaults()) _cloudAlbedo = _clouds.settings.model.albedo; else _clouds = null;
            _saved = true;
        }

        void ApplySky(in LookValues v)
        {
            Save();
            // Each component is marked dirty only when one of its values changes: a dirty sky block is sent to the
            // library again and can re-capture the sky light, so a post-only change (exposure, grade) costs nothing here.
            if (_sun != null)
            {
                bool changed = Set(ref _sun.settings.illuminanceLux, _sunLux * v.sunIntensity);
                changed |= Set(ref _sun.settings.color, Mul(_sunColor, v.sunTint));
                if (changed) _sun.MarkDirty();
                if (v.overrideSunAngle)
                {
                    var rotation = Quaternion.Euler(v.sunElevationDeg, v.sunAzimuthDeg + 180f, 0f);
                    if (_sun.transform.rotation != rotation) _sun.transform.rotation = rotation;
                }
                else if (_sun.transform.rotation != _sunRotation && _appliedAngle)
                    _sun.transform.rotation = _sunRotation;
                _appliedAngle = v.overrideSunAngle;
            }
            if (_atmosphere != null && Set(ref _atmosphere.settings.skyLuminanceFactor, Mul(_atmosphereFactor, v.skyTint)))
                _atmosphere.MarkDirty();
            if (_fog != null)
            {
                bool changed = Set(ref _fog.settings.densityPerM, _fogDensity * v.fogDensity);
                changed |= Set(ref _fog.settings.inscatteringLuminance, Mul(_fogColor, v.fogTint));
                if (changed) _fog.MarkDirty();
            }
            if (_clouds != null && Set(ref _clouds.settings.model.albedo, Mul(_cloudAlbedo, v.cloudTint)))
                _clouds.MarkDirty();
        }

        static bool Set(ref float field, float value)
        {
            if (field == value) return false;
            field = value;
            return true;
        }

        static bool Set(ref Color field, Color value)
        {
            if (field == value) return false; // Color == compares within a tiny epsilon
            field = value;
            return true;
        }

        bool _appliedAngle;

        static Color Mul(Color a, Color b) => new Color(a.r * b.r, a.g * b.g, a.b * b.b, a.a);

        void EnsureVolume()
        {
            if (_volume != null) return;
            _volumeObject = new GameObject("Storm Look Volume") { hideFlags = HideFlags.HideAndDontSave };
            _volumeObject.transform.SetParent(transform, false);
            _volume = _volumeObject.AddComponent<Volume>();
            _volume.isGlobal = true;
            _volume.priority = volumePriority;
            _volume.weight = 1f;
            _profile = ScriptableObject.CreateInstance<VolumeProfile>();
            _profile.hideFlags = HideFlags.HideAndDontSave;
            _grade = _profile.Add<ColorAdjustments>(false);
            _grade.postExposure.overrideState = true; _grade.saturation.overrideState = true;
            _grade.contrast.overrideState = true; _grade.colorFilter.overrideState = true;
            _white = _profile.Add<WhiteBalance>(false);
            _white.temperature.overrideState = true;
            _vignette = _profile.Add<Vignette>(false);
            _vignette.intensity.overrideState = true; _vignette.smoothness.overrideState = true; _vignette.color.overrideState = true;
            _vignette.smoothness.value = 0.45f; _vignette.color.value = Color.black;
            _bloom = _profile.Add<Bloom>(false);
            _bloom.intensity.overrideState = true;
            _volume.sharedProfile = _profile;
        }

        void ApplyPost(in LookValues v)
        {
            EnsureVolume();
            _volume.priority = volumePriority;
            _grade.postExposure.value = v.exposure;
            _grade.saturation.value = v.saturation;
            _grade.contrast.value = v.contrast;
            _grade.colorFilter.value = v.colorFilter;
            _white.temperature.value = v.temperature;
            _vignette.intensity.value = v.vignette;
            _bloom.intensity.value = v.bloom;
        }

        /// <summary>Puts the sky and the post-processing back as the scene had them.</summary>
        public void Restore()
        {
            if (_saved)
            {
                if (_sun != null)
                {
                    _sun.settings.illuminanceLux = _sunLux; _sun.settings.color = _sunColor; _sun.transform.rotation = _sunRotation; _sun.MarkDirty();
                }
                if (_atmosphere != null) { _atmosphere.settings.skyLuminanceFactor = _atmosphereFactor; _atmosphere.MarkDirty(); }
                if (_fog != null) { _fog.settings.densityPerM = _fogDensity; _fog.settings.inscatteringLuminance = _fogColor; _fog.MarkDirty(); }
                if (_clouds != null) { _clouds.settings.model.albedo = _cloudAlbedo; _clouds.MarkDirty(); }
                _saved = false;
            }
            if (_volumeObject != null) { if (Application.isPlaying) Destroy(_volumeObject); else DestroyImmediate(_volumeObject); }
            if (_profile != null) { if (Application.isPlaying) Destroy(_profile); else DestroyImmediate(_profile); }
            _volumeObject = null; _volume = null; _profile = null; _grade = null; _white = null; _vignette = null; _bloom = null;
            _hasLast = false; _applied = false; _appliedAngle = false;
        }
    }
}
