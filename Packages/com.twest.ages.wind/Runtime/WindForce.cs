// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>A force volume. Instances it reaches are simulated on their own.</summary>
    [ExecuteAlways, AddComponentMenu("AGES/Wind/Wind Force")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep it current
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    public class WindForce : MonoBehaviour
    {
        public enum Basis { Radial, Directional, Swirl, Cone }
        public enum EventType { Blast, Pulse, Burst }

        internal static readonly List<WindForce> Active = new List<WindForce>();

        [Tooltip("Shape of the force: radial, directional, swirl, or cone.")]
        public Basis basis = Basis.Radial;
        [Tooltip("Only apply pressure through events (Fire).")]
        public bool eventOnly;
        [Tooltip("Peak dynamic pressure at the origin, in pascals.")]
        public float pressure = 100f;
        [Min(0)] public float radius = 8f;
        [Min(0)] public float falloffPower = 2f;
        [Range(0, 1)] public float lobeAmount;
        [Min(0)] public float halfHeight;
        [Min(0)] public float swirlCoreRadius = 1f;
        [Range(1, 90)] public float coneHalfAngle = 30f;
        [Min(0)] public float turbulenceScale = 1f;
        [Min(0)] public float turbulenceRate = 1f;

        [Header("Event (Fire)")]
        [Tooltip("Kind of event pressure: blast, pulse, or burst.")]
        public EventType eventType = EventType.Blast;
        [Tooltip("Peak pressure of the event in pascals.")]
        public float eventPressure = 100f;
        [Min(0.01f)] public float duration = 0.12f;
        [Min(0)] public float suction = 1f;
        [Min(0.001f)] public float attack = 0.05f;
        [Min(0)] public float hold = 0.1f;
        [Min(0)] public float decay = 0.2f;

        internal int pendingEvents;

        /// <summary>Starts a transient event at the force's position on the next wind frame.</summary>
        public void Fire() => pendingEvents++;

        void OnEnable() => Active.Add(this);
        void OnDisable() => Active.Remove(this);

        internal unsafe AgesWindForceDesc ToNative()
        {
            return new AgesWindForceDesc
            {
                size = (uint)sizeof(AgesWindForceDesc),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                basis = (uint)basis,
                flags = AgesWindH.AGES_WIND_FORCE_ENABLED | (eventOnly ? AgesWindH.AGES_WIND_FORCE_EVENT_ONLY : 0u),
                origin = WindMath.ToNative(transform.position),
                direction = WindMath.ToNative(basis == Basis.Swirl ? transform.up : transform.forward),
                pressure_pa = pressure,
                radius = radius,
                falloff_power = falloffPower,
                lobe_amount = lobeAmount,
                half_height = halfHeight,
                swirl_core_radius = swirlCoreRadius,
                cone_half_angle_rad = coneHalfAngle * Mathf.Deg2Rad,
                turbulence_scale = turbulenceScale,
                turbulence_rate = turbulenceRate,
                propagation_speed_mps = 34f,
                strength_variance_hz = 0.5f,
            };
        }

        internal unsafe AgesWindEventDesc EventToNative()
        {
            return new AgesWindEventDesc
            {
                size = (uint)sizeof(AgesWindEventDesc),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                type = (uint)eventType,
                pressure_pa = eventPressure,
                duration_s = duration,
                suction = suction,
                attack_s = attack,
                hold_s = hold,
                decay_s = decay,
            };
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = Color.yellow;
            if (basis != Basis.Directional) Gizmos.DrawWireSphere(transform.position, radius);
            Gizmos.DrawRay(transform.position, (basis == Basis.Swirl ? transform.up : transform.forward) * 3f);
        }
    }
}
