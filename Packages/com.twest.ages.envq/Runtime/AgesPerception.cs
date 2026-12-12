// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using H = Ages.Envq.AgesEnvqH;

namespace Ages.Envq
{
    /// <summary>What a listener knows about one entity through one sense.</summary>
    public struct AgesPercept
    {
        public ulong entityId;
        public AgesSense sense;
        public Vector3 location;
        public Vector3 receiverLocation;
        public float strength;
        public float age;
        public uint tag; // AgesCore.NameId of the reported tag, 0 = none
        public bool sensed;
        public bool expired;
        public bool hostile;
        public bool friendly;
        public bool dominant;

        public AgesQueryEntity Entity => AgesQueryEntity.Find(entityId);

        internal static AgesPercept From(in AgesEnvqPerceptionEvent e) => new AgesPercept
        {
            entityId = e.entity,
            sense = (AgesSense)e.sense,
            location = Envq.Vec(e.stimulus_location),
            receiverLocation = Envq.Vec(e.receiver_location),
            strength = e.strength,
            age = e.age,
            tag = e.tag,
            sensed = (e.flags & H.AGES_ENVQ_STIM_SENSED) != 0,
            expired = (e.flags & H.AGES_ENVQ_STIM_EXPIRED) != 0,
            hostile = (e.flags & H.AGES_ENVQ_STIM_HOSTILE) != 0,
            friendly = (e.flags & H.AGES_ENVQ_STIM_FRIENDLY) != 0,
            dominant = (e.flags & H.AGES_ENVQ_STIM_DOMINANT) != 0,
        };
    }

    /// <summary>A listener: senses entities and remembers them. Its body is the Query Entity.</summary>
    [AddComponentMenu("AGES/Environment Queries/Perception Listener")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/Perception.png")]
    [RequireComponent(typeof(AgesQueryEntity))]
    [DisallowMultipleComponent]
    [ExecuteAlways] // registered in Edit Mode too, for tools and validators that call Step
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesPerception : MonoBehaviour
    {
        [Tooltip("Senses this listener has and how it treats old stimuli.")]
        public AgesSenseSettings settings;
        [Tooltip("Where it sees from and which way it looks. Empty: this transform, raised by Eye height.")]
        public Transform eye;
        [Tooltip("Height in meters above this transform where it sees from, when no eye transform is set.")]
        public float eyeHeight = 1.6f;

        public event Action<AgesPercept> PerceptionUpdated;
        public event Action<ulong> Forgotten;

        internal AgesEnvqListener Listener;
        internal AgesQueryWorld World;
        internal bool Dirty = true;

        public AgesQueryEntity Body { get; private set; }
        public Vector3 EyePosition => eye != null ? eye.position : transform.position + Vector3.up * eyeHeight;
        public Vector3 EyeDirection => eye != null ? eye.forward : transform.forward;

        static readonly List<AgesPerception> s_All = new List<AgesPerception>();
        public static IReadOnlyList<AgesPerception> All => s_All;

        void OnEnable()
        {
            Body = GetComponent<AgesQueryEntity>();
            Dirty = true;
            s_All.Add(this);
        }

        void OnDisable()
        {
            s_All.Remove(this);
            if (World != null) World.DestroyListener(this);
        }

        void OnValidate() => Dirty = true;

        /// <summary>Call after changing the settings asset or the body's team.</summary>
        public void MarkDirty() => Dirty = true;

        /// <summary>Everything remembered, one row per entity and sense.</summary>
        public void GetKnown(List<AgesPercept> into)
        {
            into.Clear();
            if (World != null) World.Known(this, into);
        }

        /// <summary>Forgets one entity, or everything when null.</summary>
        public void Forget(AgesQueryEntity entity = null)
        {
            if (World != null) World.Forget(this, entity != null ? entity.Id : 0);
        }

        readonly List<AgesPercept> _gizmoKnown = new List<AgesPercept>();

        void OnDrawGizmosSelected()
        {
            if (settings == null) return;
            Vector3 at = EyePosition, forward = EyeDirection;
            if (settings.sight.enabled)
            {
                float half = settings.peripheralVisionHalfAngle;
                Gizmos.color = new Color(1f, 0.85f, 0.2f);
                DrawArc(at, forward, half, settings.sightRadius);
                Gizmos.color = new Color(1f, 0.85f, 0.2f, 0.35f);
                DrawArc(at, forward, half, settings.loseSightRadius);
            }
            if (settings.hearing.enabled)
            {
                Gizmos.color = new Color(0.3f, 0.7f, 1f, 0.4f);
                DrawArc(at, forward, 180f, settings.hearingRange);
            }
            if (!Application.isPlaying) return;
            GetKnown(_gizmoKnown);
            foreach (var p in _gizmoKnown)
            {
                // Fresh stimuli are solid; old ones fade.
                Gizmos.color = new Color(p.sensed ? 0.3f : 1f, p.sensed ? 1f : 0.4f, 0.3f, p.expired ? 0.2f : 1f / (1f + 0.25f * p.age));
                Gizmos.DrawWireSphere(p.location, 0.3f);
                Gizmos.DrawLine(at, p.location);
#if UNITY_EDITOR
                UnityEditor.Handles.Label(p.location + Vector3.up * 0.4f, $"{p.sense} {p.age:0.0} s");
#endif
            }
        }

        // A horizontal arc of +-half degrees about `forward`, with its edges.
        static void DrawArc(Vector3 center, Vector3 forward, float half, float radius)
        {
            forward = Vector3.ProjectOnPlane(forward, Vector3.up).normalized;
            const int steps = 32;
            Vector3 previous = center + Quaternion.AngleAxis(-half, Vector3.up) * forward * radius;
            if (half < 180f) Gizmos.DrawLine(center, previous);
            for (int i = 1; i <= steps; i++)
            {
                Vector3 next = center + Quaternion.AngleAxis(-half + 2f * half * i / steps, Vector3.up) * forward * radius;
                Gizmos.DrawLine(previous, next);
                previous = next;
            }
            if (half < 180f) Gizmos.DrawLine(center, previous);
        }

        internal void Dispatch(in AgesEnvqPerceptionEvent e)
        {
            try
            {
                if (e.kind == H.AGES_ENVQ_PERCEPT_FORGOTTEN) Forgotten?.Invoke(e.entity);
                else PerceptionUpdated?.Invoke(AgesPercept.From(e));
            }
            catch (Exception ex) { Debug.LogException(ex); }
        }
    }

    /// <summary>Reports what listeners can sense besides sight. Events reach them at the next update.</summary>
    public static class AgesPerceptionEvents
    {
        static uint Tag(string tag) => string.IsNullOrEmpty(tag) ? 0u : AgesCore.NameId(tag);

        static void Send(AgesEnvqSenseEvent e)
        {
            foreach (var w in AgesQueryWorld.Live) w.Report(e);
        }

        static void SendTo(AgesPerception listener, AgesEnvqSenseEvent e)
        {
            if (listener == null || listener.World == null || listener.Listener.id == 0) return;
            e.listener = listener.Listener;
            listener.World.Report(e);
        }

        /// <summary>A sound every listener in hearing range may hear. maxRange 0 = no limit.</summary>
        public static void ReportNoise(Vector3 location, AgesQueryEntity instigator, float loudness = 1f,
                                       float maxRange = 0f, string tag = null) =>
            Send(new AgesEnvqSenseEvent
            {
                kind = H.AGES_ENVQ_SENSE_EVENT_NOISE,
                location = Envq.Vec(location),
                instigator = instigator != null ? instigator.Id : 0,
                team = instigator != null ? (uint)instigator.team : 255u,
                strength = loudness,
                range = maxRange,
                tag = Tag(tag),
            });

        public static void ReportTouch(AgesPerception listener, AgesQueryEntity other, Vector3 location)
        {
            if (other == null) return;
            SendTo(listener, new AgesEnvqSenseEvent
            {
                kind = H.AGES_ENVQ_SENSE_EVENT_TOUCH,
                instigator = other.Id,
                team = (uint)other.team,
                location = Envq.Vec(location),
            });
        }

        public static void ReportDamage(AgesPerception victim, AgesQueryEntity instigator, float amount,
                                        Vector3 eventLocation, Vector3 hitLocation, string tag = null)
        {
            if (instigator == null) return;
            SendTo(victim, new AgesEnvqSenseEvent
            {
                kind = H.AGES_ENVQ_SENSE_EVENT_DAMAGE,
                instigator = instigator.Id,
                strength = amount,
                location = Envq.Vec(eventLocation),
                location2 = Envq.Vec(hitLocation),
                tag = Tag(tag),
            });
        }

        /// <summary>Tells every listener of `team` within range where `enemy` was last known to be.</summary>
        public static void ReportTeam(int team, AgesQueryEntity enemy, Vector3 lastKnownLocation, Vector3 origin,
                                      float range, float strength = 1f, float age = 0f)
        {
            if (enemy == null) return;
            Send(new AgesEnvqSenseEvent
            {
                kind = H.AGES_ENVQ_SENSE_EVENT_TEAM,
                team = (uint)team,
                instigator = enemy.Id,
                location = Envq.Vec(lastKnownLocation),
                location2 = Envq.Vec(origin),
                range = range,
                strength = strength,
                age = age,
            });
        }

        /// <summary>The listener predicts where `target` will be in `seconds`.</summary>
        public static void RequestPrediction(AgesPerception listener, AgesQueryEntity target, float seconds)
        {
            if (target == null) return;
            SendTo(listener, new AgesEnvqSenseEvent
            {
                kind = H.AGES_ENVQ_SENSE_EVENT_PREDICTION,
                instigator = target.Id,
                range = seconds,
            });
        }

        /// <summary>A stimulus the host computed itself.</summary>
        public static void ReportHost(AgesPerception listener, AgesQueryEntity source, AgesSense sense, Vector3 location,
                                      float strength = 1f, string tag = null, bool failed = false)
        {
            if (source == null || listener == null) return;
            SendTo(listener, new AgesEnvqSenseEvent
            {
                kind = H.AGES_ENVQ_SENSE_EVENT_HOST,
                instigator = source.Id,
                sense = (int)sense,
                location = Envq.Vec(location),
                location2 = Envq.Vec(listener.EyePosition),
                strength = strength,
                tag = Tag(tag),
                flags = failed ? H.AGES_ENVQ_SENSE_EVENT_FAILED : 0u,
            });
        }
    }
}
