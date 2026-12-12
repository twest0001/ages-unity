// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Wind;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>
    /// Where characters read the wind: the AGES wind world when one is running, plus a uniform wind and a provider
    /// that any other system (a weather timeline, a gust script) can set.
    /// </summary>
    public static class CharacterWind
    {
        /// <summary>A wind (m/s) added everywhere.</summary>
        public static Vector3 Uniform;

        /// <summary>Extra wind (m/s) by position; null for none.</summary>
        public static Func<Vector3, Vector3> Provider;

        /// <summary>Whether to read the AGES wind world.</summary>
        public static bool UseWindWorld = true;

        /// <summary>The wind velocity (m/s) at a position.</summary>
        public static Vector3 Sample(Vector3 position)
        {
            Vector3 v = Uniform;
            if (UseWindWorld)
            {
                var world = WindWorld.Main;
                if (world != null && world.IsRunning && world.Sample(position, out var w)) v += w;
            }
            if (Provider != null) v += Provider(position);
            return v;
        }

        /// <summary>Clears every override (tests, scene changes).</summary>
        public static void Reset()
        {
            Uniform = Vector3.zero;
            Provider = null;
            UseWindWorld = true;
        }
    }

    /// <summary>
    /// Wind on a character: a simulated character takes drag from the wind on every bone; a standing one stumbles in
    /// strong gusts and is knocked down in extreme ones. The wind comes from <see cref="CharacterWind"/> (the AGES
    /// wind world, a uniform wind, or a provider).
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Character Setup/Ragdoll Wind")]
    [Icon("Packages/com.twest.ages.charactersetup/Editor/Icons/AgesCharactersetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.charactersetup/Documentation~/index.md")]
    public sealed class RagdollWind : MonoBehaviour
    {
        [Tooltip("The character. Empty: found on this object.")] public AgesCharacterRagdoll ragdoll;
        [Range(0f, 1f), Tooltip("How exposed the character is: 1 in the open, 0 inside a building. A game sets this from where the character stands.")] public float exposure = 1f;
        [Min(0), Tooltip("Drag coefficient of a body in the wind.")] public float dragCoefficient = 1.1f;
        [Min(0), Tooltip("Scale on the wind force on a simulated character: 1 is physical, more is funnier.")] public float forceScale = 1f;
        [Min(0), Tooltip("Largest wind force on one bone, per kg of its mass (m/s²).")] public float maxAcceleration = 60f;
        [Min(0), Tooltip("Wind speed (m/s) at which a standing character begins to stumble.")] public float stumbleSpeed = 17f;
        [Min(0), Tooltip("Wind speed (m/s) that knocks a standing character down.")] public float knockdownSpeed = 28f;
        [Min(0), Tooltip("Seconds between stumbles caused by wind.")] public float stumbleCooldown = 2.5f;
        [Min(0), Tooltip("Frontal area of a standing person in m², for the push on a standing character.")] public float standingArea = 0.7f;

        const float AirDensity = 1.2f;
        float _cooldown;

        /// <summary>The wind (m/s) on the character right now.</summary>
        public Vector3 CurrentWind { get; private set; }

        void Reset() => ragdoll = GetComponent<AgesCharacterRagdoll>();

        void FixedUpdate() => Tick(Time.fixedDeltaTime);

        /// <summary>One wind step; runs from FixedUpdate, tests call it directly.</summary>
        public void Tick(float dt)
        {
            if (ragdoll == null) ragdoll = GetComponent<AgesCharacterRagdoll>();
            if (ragdoll == null || ragdoll.Hips == null) return;
            _cooldown -= dt;
            var hips = ragdoll.Hips;
            Vector3 wind = CharacterWind.Sample(hips.position) * exposure;
            CurrentWind = wind;
            float speed = new Vector3(wind.x, 0f, wind.z).magnitude;

            if (ragdoll.State == RagdollState.Active && speed >= knockdownSpeed)
            {
                ragdoll.Fall(Push(wind) * 1.2f);
                _cooldown = stumbleCooldown;
                return;
            }
            if (ragdoll.IsSimulated)
            {
                foreach (var b in ragdoll.bodies)
                {
                    if (b == null || b.body == null || b.body.isKinematic) continue;
                    Vector3 rel = wind - b.body.linearVelocity;
                    float v = rel.magnitude;
                    if (v < 0.05f) continue;
                    Vector3 dir = rel / v;
                    float area = ProjectedArea(b.collider, dir);
                    float force = 0.5f * AirDensity * dragCoefficient * area * v * v * forceScale;
                    force = Mathf.Min(force, maxAcceleration * b.body.mass);
                    b.body.AddForce(dir * force, ForceMode.Force);
                }
                return;
            }

            if (!ragdoll.IsStanding) return;
            if (speed >= knockdownSpeed)
            {
                ragdoll.Fall(Push(wind) * 1.2f);
                _cooldown = stumbleCooldown;
            }
            else if (speed >= stumbleSpeed && _cooldown <= 0f)
            {
                // The push grows with the gust: the character staggers downwind.
                ragdoll.Stumble(Push(wind));
                _cooldown = stumbleCooldown;
            }
        }

        Vector3 Push(Vector3 wind)
        {
            // Impulse from the wind force over about a quarter second, never below the stumble threshold.
            Vector3 flat = new Vector3(wind.x, 0f, wind.z);
            float v = flat.magnitude;
            if (v < 1e-3f) return Vector3.zero;
            float force = 0.5f * AirDensity * dragCoefficient * standingArea * v * v;
            float size = Mathf.Max(force * 0.25f, ragdoll.stumbleImpulse * 1.05f);
            return flat / v * size;
        }

        /// <summary>The share of a collider's bounds that faces the wind direction (m²).</summary>
        static float ProjectedArea(Collider c, Vector3 dir)
        {
            if (c == null) return 0.02f;
            var s = c.bounds.size;
            dir = new Vector3(Mathf.Abs(dir.x), Mathf.Abs(dir.y), Mathf.Abs(dir.z));
            return dir.x * s.y * s.z + dir.y * s.x * s.z + dir.z * s.x * s.y;
        }
    }
}
