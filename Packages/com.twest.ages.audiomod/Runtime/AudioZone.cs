// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.AudioMod
{
    public enum ZoneShape { Sphere = 0, Box = 1, Capsule = 2 }

    [Flags]
    public enum ZonePayload { Volume = 1, LowPass = 2, Reverb = 4, Send = 8, MixerOverride = 16 }

    /// <summary>
    /// A shape that changes how things sound inside and outside of it. Of the
    /// zones at a point, only those with the highest priority apply, per payload.
    /// </summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Audio Modulation/Audio Zone")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodComponent.png")]
    public sealed unsafe class AudioZone : MonoBehaviour
    {
        [Tooltip("Empty = the first active world")] public AudioModWorld world;
        [Tooltip("Shape of the zone: box, sphere, or capsule.")]
        public ZoneShape shape = ZoneShape.Box;
        [Tooltip("Box: half extents. Sphere: x = radius. Capsule: x = radius, y = half height with the caps.")]
        public Vector3 halfExtents = new Vector3(5f, 3f, 5f);
        [Tooltip("Which effects the zone applies: volume, low-pass, reverb, send, or mixer override.")]
        public ZonePayload payload = ZonePayload.Volume | ZonePayload.LowPass;
        [Tooltip("Of overlapping zones, only those with the highest priority apply.")]
        public int priority;

        [Header("Volume")]
        [Tooltip("Heard from inside, applied to sounds outside")] [Range(0f, 1f)] public float exteriorVolume = 1f;
        [Min(0f)] public float exteriorTime = 0.5f;
        [Tooltip("Heard from outside, applied to sounds inside")] [Range(0f, 1f)] public float interiorVolume = 1f;
        [Min(0f)] public float interiorTime = 0.5f;
        [Header("Low-pass (Hz)")]
        [Range(20f, 20000f)] public float exteriorLowPass = 20000f;
        [Min(0f)] public float exteriorLowPassTime = 0.5f;
        [Range(20f, 20000f)] public float interiorLowPass = 20000f;
        [Min(0f)] public float interiorLowPassTime = 0.5f;
        [Header("Reported to the listener")]
        [Tooltip("Name of the reverb reported to the listener while inside the zone.")]
        public string reverb;
        [Tooltip("Volume of the reverb from 0 (silent) to 1 (full).")]
        public float reverbVolume = 0.5f;
        [Tooltip("Time in seconds to fade the reverb in and out.")]
        public float reverbFade = 2f;
        [Tooltip("Name of the send reported to the listener while inside the zone.")]
        public string send;
        [Tooltip("Level of the send from 0 (silent) to 1 (full).")]
        public float sendLevel = 1f;
        [Tooltip("Name of a mixer override reported to the listener while inside the zone.")]
        public string mixerOverride;

        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] static uint s_NextId;
        [NonSerialized] uint _id;
        [NonSerialized] AudioModWorld _sentTo;
        [NonSerialized] int _sentEpoch;
        [NonSerialized] bool _dirty = true;

        void OnEnable() { if (_id == 0) _id = ++s_NextId; _dirty = true; }
        void OnValidate() => _dirty = true;
        void OnDisable() => Remove();

        void Update()
        {
            if (!Application.isPlaying) return;
            var w = world != null ? world : AudioModWorld.Active;
            if (w == null || !w.IsValid) return;
            if (w == _sentTo && w.Epoch == _sentEpoch && !_dirty && !transform.hasChanged) return;
            if (w != _sentTo) Remove();
            Send(w);
        }

        static uint Id(string name) => string.IsNullOrEmpty(name) ? 0u : AgesCore.NameId(name);

        void Send(AudioModWorld w)
        {
            var q = transform.rotation;
            var zone = new AgesAmZone
            {
                size = (uint)sizeof(AgesAmZone), version = 1, id = _id,
                flags = AgesAudiomodH.AGES_AM_ZONE_FLAG_ENABLED,
                payload = (uint)payload & 31u, priority = priority, shape = (int)shape,
                center = AudioModWorld.ToAges(transform.position),
                rotation = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                half_extents = AudioModWorld.ToAges(Vector3.Scale(halfExtents, Abs(transform.lossyScale))),
                exterior_volume = exteriorVolume, exterior_time = exteriorTime,
                interior_volume = interiorVolume, interior_time = interiorTime,
                exterior_lpf = exteriorLowPass, exterior_lpf_time = exteriorLowPassTime,
                interior_lpf = interiorLowPass, interior_lpf_time = interiorLowPassTime,
                reverb_id = Id(reverb), reverb_volume = reverbVolume, reverb_fade = reverbFade,
                send_id = Id(send), send_level = sendLevel, override_id = Id(mixerOverride),
            };
            var system = AudioModSystem.Handle;
            int r = system.Api.zone_set(system.Context, w.Handle, &zone);
            if (r < 0) Debug.LogWarning($"Audio zone '{name}' was rejected: {AgesCore.ResultName(r)}", this);
            _sentTo = w;
            _sentEpoch = w.Epoch;
            _dirty = false;
            transform.hasChanged = false;
        }

        void Remove()
        {
            if (_sentTo != null && _sentTo.IsValid && _sentTo.Epoch == _sentEpoch)
            {
                var system = AudioModSystem.Handle;
                system.Api.zone_remove(system.Context, _sentTo.Handle, _id);
            }
            _sentTo = null;
        }

        static Vector3 Abs(Vector3 v) => new Vector3(Mathf.Abs(v.x), Mathf.Abs(v.y), Mathf.Abs(v.z));
    }
}
