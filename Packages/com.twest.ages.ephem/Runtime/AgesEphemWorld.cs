// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ephem
{
    /// <summary>
    /// Owns one native day cycle and drives the sun and moon lights from it. The
    /// AGES sky (and URP) light the scene from these directional lights.
    /// Frame order: modifiers_update, advance, evaluate, sample_channels.
    /// </summary>
    [ExecuteAlways]
    [DefaultExecutionOrder(-50)]
    [AddComponentMenu("AGES/Ephem/Day Cycle World")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.ephem/Editor/Icons/AgesEphemWorld.png")]
    public sealed unsafe class AgesEphemWorld : MonoBehaviour
    {
        [Tooltip("Day profile that sets the place, date, clock and channels.")]
        public AgesDayProfile profile;
        [Header("Lights")]
        [Tooltip("Light that is turned to follow the sun.")]
        public Light sunLight;
        [Tooltip("Light that is turned to follow the moon.")]
        public Light moonLight;
        [Tooltip("Sun light intensity at full strength; it fades as the sun sinks.")]
        [Min(0)] public float sunIntensity = 1.5f;
        [Tooltip("Moon light intensity at full strength; it fades with the moon's phase and with daylight.")]
        [Min(0)] public float moonIntensity = 0.08f;
        [Tooltip("Off when something else sets the intensity, e.g. an AGES Sky Light.")]
        public bool driveSunIntensity = true;
        [Tooltip("Set the moon light's intensity from the moon's phase and the daylight; turn off when something else sets it.")]
        public bool driveMoonIntensity = true;
        [Tooltip("Register the sun light as the scene's main sun in the render settings.")]
        public bool setRenderSettingsSun = true;
        [Header("Viewer for modifier volumes (empty = main camera)")]
        [Tooltip("Transform that day modifier volumes test against; empty uses the main camera.")]
        public Transform viewer;
        [Header("Edit mode")]
        [Range(0, 24), Tooltip("Time shown while not playing.")] public float previewHour = 12;

        static readonly List<AgesEphemWorld> s_All = new List<AgesEphemWorld>();
        public static IReadOnlyList<AgesEphemWorld> All => s_All;
        public static AgesEphemWorld Main => s_All.Count > 0 ? s_All[0] : null;

        public event Action<AgesEphemWorld> FrameUpdated;

        AgesEphem _id;
        AgesEphemFrame _frame;
        int _profileVersion;
        bool _wasPlaying;
        AgesDayProfile _uploaded;
        readonly List<uint> _channels = new List<uint>();
        readonly Dictionary<uint, int> _modifiers = new Dictionary<uint, int>(); // id -> version sent
        readonly List<uint> _stale = new List<uint>();

        public bool IsReady => _id.id != 0 && _frame.julian_date_utc != 0;
        public AgesEphemFrame Frame => _frame;
        public AgesEphem NativeId => _id;
        public static Vector3 ToVector3(AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public Vector3 SunDirection => ToVector3(_frame.sun.direction);
        public Vector3 MoonDirection => ToVector3(_frame.moon.direction);

        void OnEnable() => s_All.Add(this);

        void OnDisable()
        {
            s_All.Remove(this);
            Release();
        }

        void Update() => Tick(Application.isPlaying ? Time.deltaTime : 0);

        void Release()
        {
            if (_id.id != 0 && EphemSystem.Handle.IsAttached)
                EphemSystem.Handle.Api.destroy(EphemSystem.Handle.Context, _id);
            _id = default;
            _frame = default;
            _uploaded = null;
            _channels.Clear();
            _modifiers.Clear();
        }

        /// <summary>One frame of the day cycle. Update calls it; editor tools may call it with 0.</summary>
        public void Tick(float deltaTime)
        {
            if (profile == null || !EphemSystem.TryOpen()) return;
            var h = EphemSystem.Handle;
            if (_id.id == 0)
            {
                AgesEphem id = default;
                AgesCore.Check(h.Api.create(h.Context, null, &id), "ephem create");
                _id = id;
                _uploaded = null;
            }
            if (_wasPlaying != Application.isPlaying)
            {
                // Entering play without a reload: the preview stopped the clock.
                _wasPlaying = Application.isPlaying;
                _uploaded = null;
            }
            if (_uploaded != profile || _profileVersion != profile.Version) Upload();
            if (!Application.isPlaying) SetTime(previewHour, false);

            SendModifiers();
            int result = h.Api.advance(h.Context, _id, Mathf.Max(0, deltaTime));
            if (result == AgesAbiH.AGES_ERR_INVALID_HANDLE)
            {
                // The library was swapped without its state: start again next frame.
                _id = default;
                _channels.Clear();
                _modifiers.Clear();
                return;
            }
            AgesCore.Check(result, "ephem advance");
            var frame = new AgesEphemFrame { size = (uint)sizeof(AgesEphemFrame), version = 1 };
            AgesCore.Check(h.Api.evaluate(h.Context, _id, &frame), "ephem evaluate");
            _frame = frame;
            DriveLights();
            FrameUpdated?.Invoke(this);
        }

        void Upload()
        {
            var h = EphemSystem.Handle;
            bool keepTime = _uploaded == profile && Application.isPlaying;
            AgesDayProfile p = profile;

            var desc = new AgesEphemDesc
            {
                size = (uint)sizeof(AgesEphemDesc), version = 1, sun_solver = (int)p.sunSolver,
                accuracy_earth = AgesEphemH.AGES_EPHEM_ACCURACY_FULL,
                accuracy_planets = AgesEphemH.AGES_EPHEM_ACCURACY_MILLI,
            };
            AgesCore.Check(h.Api.set_desc(h.Context, _id, &desc), "ephem set_desc");
            var observer = p.ToObserver();
            AgesCore.Check(h.Api.set_observer(h.Context, _id, &observer), "ephem set_observer");
            var dst = p.ToDst();
            AgesCore.Check(h.Api.set_dst(h.Context, _id, &dst), "ephem set_dst");
            if (!keepTime) SetDate(p.year, p.month, p.day);

            double time = p.startHour;
            if (keepTime)
            {
                var current = new AgesEphemClock { size = (uint)sizeof(AgesEphemClock), version = 1 };
                AgesCore.Check(h.Api.get_clock(h.Context, _id, &current), "ephem get_clock");
                time = current.time_hours;
            }
            uint flags = 0;
            if (p.run) flags |= AgesEphemH.AGES_EPHEM_CLOCK_RUN;
            if (p.advanceDate) flags |= AgesEphemH.AGES_EPHEM_CLOCK_ADVANCE_DATE;
            var clock = new AgesEphemClock
            {
                size = (uint)sizeof(AgesEphemClock), version = 1,
                day_length_hours = Math.Max(p.dayLengthHours, 0.001), time_per_cycle_s = p.realSecondsPerDay,
                initial_time_hours = p.startHour, time_hours = time, flags = flags,
            };
            AgesCore.Check(h.Api.set_clock(h.Context, _id, &clock), "ephem set_clock");

            AgesEphemKey[] warp = AgesDayProfile.ToKeys(p.timeCurve);
            fixed (AgesEphemKey* keys = warp)
                AgesCore.Check(h.Api.set_time_curve(h.Context, _id, keys, (uint)warp.Length,
                                                    AgesEphemH.AGES_EPHEM_INTERP_HERMITE), "ephem set_time_curve");

            foreach (uint id in _channels) h.Api.channel_remove(h.Context, _id, id);
            _channels.Clear();
            foreach (DayChannel c in p.channels)
            {
                if (c == null || string.IsNullOrEmpty(c.name)) continue;
                AgesEphemKey[] data = c.kind == DayChannelKind.Keys ? AgesDayProfile.ToKeys(c.curve)
                                                                    : Array.Empty<AgesEphemKey>();
                fixed (AgesEphemKey* keys = data)
                {
                    var d = new AgesEphemChannelDesc
                    {
                        size = (uint)sizeof(AgesEphemChannelDesc), version = 1, id = AgesCore.NameId(c.name),
                        kind = (int)c.kind, interp = AgesEphemH.AGES_EPHEM_INTERP_HERMITE,
                        amplitude = c.amplitude, frequency = c.frequency, phase_shift = c.phase,
                        vertical_shift = c.shift,
                        keys = new AgesCview { data = keys, count = (ulong)data.Length, stride = (uint)sizeof(AgesEphemKey) },
                    };
                    AgesCore.Check(h.Api.channel_set(h.Context, _id, &d), "ephem channel_set");
                    _channels.Add(d.id);
                }
            }
            _uploaded = p;
            _profileVersion = p.Version;
        }

        public void SetDate(int year, int month, int day)
        {
            if (_id.id == 0) return;
            var h = EphemSystem.Handle;
            var date = new AgesEphemDate { year = year, month = month, day = day };
            AgesCore.Check(h.Api.set_date(h.Context, _id, &date), "ephem set_date");
        }

        /// <summary>Moves the clock. <paramref name="keepRunning"/> false stops it (previews).</summary>
        public void SetTime(double hours, bool keepRunning = true)
        {
            if (_id.id == 0) return;
            var h = EphemSystem.Handle;
            var clock = new AgesEphemClock { size = (uint)sizeof(AgesEphemClock), version = 1 };
            AgesCore.Check(h.Api.get_clock(h.Context, _id, &clock), "ephem get_clock");
            clock.time_hours = hours;
            if (!keepRunning) clock.flags &= ~AgesEphemH.AGES_EPHEM_CLOCK_RUN;
            AgesCore.Check(h.Api.set_clock(h.Context, _id, &clock), "ephem set_clock");
        }

        void SendModifiers()
        {
            var h = EphemSystem.Handle;
            Transform eye = viewer != null ? viewer : Camera.main != null ? Camera.main.transform : transform;
            var inputs = stackalloc AgesEphemModifierInput[(int)AgesEphemH.AGES_EPHEM_MAX_MODIFIERS];
            var overrides = stackalloc AgesEphemOverride[(int)AgesEphemH.AGES_EPHEM_MAX_OVERRIDES];
            uint count = 0;
            _stale.Clear();
            _stale.AddRange(_modifiers.Keys);

            foreach (AgesDayModifier m in AgesDayModifier.All)
            {
                if (m.world != null && m.world != this) continue;
                if (count >= AgesEphemH.AGES_EPHEM_MAX_MODIFIERS) break;
                _stale.Remove(m.Id);
                if (!_modifiers.TryGetValue(m.Id, out int sent) || sent != m.Version)
                {
                    int n = 0;
                    foreach (DayOverride o in m.overrides)
                    {
                        if (string.IsNullOrEmpty(o.channel) || n >= AgesEphemH.AGES_EPHEM_MAX_OVERRIDES) continue;
                        overrides[n++] = new AgesEphemOverride { channel = AgesCore.NameId(o.channel), value = o.value };
                    }
                    var d = new AgesEphemModifierDesc
                    {
                        size = (uint)sizeof(AgesEphemModifierDesc), version = 1, id = m.Id, priority = m.priority,
                        mode = (int)m.mode,
                        flags = m.holdTime ? AgesEphemH.AGES_EPHEM_MODIFIER_STATIC_TIME : 0u,
                        blend_distance = m.blendDistance, blend_time_s = Application.isPlaying ? m.blendTime : 0,
                        static_time_hours = m.heldHour,
                        overrides = new AgesCview { data = overrides, count = (ulong)n, stride = (uint)sizeof(AgesEphemOverride) },
                    };
                    AgesCore.Check(h.Api.modifier_set(h.Context, _id, &d), "ephem modifier_set");
                    _modifiers[m.Id] = m.Version;
                }
                inputs[count++] = new AgesEphemModifierInput
                {
                    id = m.Id, enabled = 1u,
                    signed_distance = m.mode == DayModifierMode.Global ? 0 : m.SignedDistance(eye.position),
                };
            }
            foreach (uint id in _stale)
            {
                h.Api.modifier_remove(h.Context, _id, id);
                _modifiers.Remove(id);
            }
            AgesCore.Check(h.Api.modifiers_update(h.Context, _id, inputs, count), "ephem modifiers_update");
        }

        /// <summary>The channel's value now, with modifiers applied.</summary>
        public bool TrySample(string channel, out float value)
        {
            value = 0;
            if (_id.id == 0 || string.IsNullOrEmpty(channel) || !EphemSystem.Handle.IsAttached) return false;
            var h = EphemSystem.Handle;
            uint id = AgesCore.NameId(channel);
            float v = 0;
            byte found = 0;
            if (h.Api.sample_channels(h.Context, _id, &id, 1, &v, &found) < 0 || found == 0) return false;
            value = v;
            return true;
        }

        public float ModifierWeight(AgesDayModifier modifier)
        {
            if (_id.id == 0 || modifier == null || !EphemSystem.Handle.IsAttached) return 0;
            var h = EphemSystem.Handle;
            uint id = modifier.Id;
            float weight = 0;
            h.Api.modifier_weights(h.Context, _id, &id, 1, &weight);
            return weight;
        }

        void DriveLights()
        {
            float sunUp = Fade((float)(_frame.sun.elevation_refracted_rad * Mathf.Rad2Deg));
            Aim(sunLight, SunDirection, driveSunIntensity ? sunIntensity * sunUp : -1);
            Aim(moonLight, MoonDirection,
                driveMoonIntensity ? moonIntensity * _frame.moon_light_scale * (1 - _frame.sun_visibility) : -1);
            if (!setRenderSettingsSun) return;
            Light main = sunUp > 0 || moonLight == null ? sunLight : moonLight;
            if (main != null && RenderSettings.sun != main) RenderSettings.sun = main;
        }

        // Full above the horizon, gone at the end of civil twilight: the sky still
        // needs the sun's light while it is a few degrees down.
        static float Fade(float elevationDeg) => Mathf.SmoothStep(0, 1, Mathf.InverseLerp(-6, 0, elevationDeg));

        // A negative intensity leaves the light's intensity alone.
        static void Aim(Light light, Vector3 towardsBody, float intensity)
        {
            if (light == null || towardsBody.sqrMagnitude < 0.5f) return;
            Vector3 up = Mathf.Abs(towardsBody.y) > 0.999f ? Vector3.forward : Vector3.up;
            light.transform.rotation = Quaternion.LookRotation(-towardsBody, up);
            if (intensity < 0) return;
            light.intensity = intensity;
            light.enabled = intensity > 1e-4f;
        }
    }
}
