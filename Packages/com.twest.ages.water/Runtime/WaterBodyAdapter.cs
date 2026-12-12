// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>The rigid body behind a floater, whichever physics world it lives in.</summary>
    public interface IWaterBodyAdapter
    {
        /// <summary>Fills the pose, velocities and mass properties. False: skip this step.</summary>
        bool TryRead(ref AgesWaterFloaterState state, out Vector3 position, out Quaternion rotation);
        void Apply(in AgesWaterFloaterResult result);
    }

    /// <summary>Where optional physics packages plug in.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the bridge registers once per domain
    public static class WaterBodyAdapters
    {
        /// <summary>Set by Ages.Water.Physics: an adapter for an AgesBody, or null.</summary>
        public static Func<GameObject, IWaterBodyAdapter> Physics;

        internal static IWaterBodyAdapter For(GameObject go)
        {
            var other = Physics?.Invoke(go);
            if (other != null) return other;
            return go.TryGetComponent<Rigidbody>(out var body) ? new RigidbodyAdapter(body) : null;
        }

        sealed class RigidbodyAdapter : IWaterBodyAdapter
        {
            readonly Rigidbody m_Body;
            public RigidbodyAdapter(Rigidbody body) => m_Body = body;

            public bool TryRead(ref AgesWaterFloaterState state, out Vector3 position, out Quaternion rotation)
            {
                position = default;
                rotation = Quaternion.identity;
                if (m_Body == null || m_Body.isKinematic) return false;
                position = m_Body.position;
                rotation = m_Body.rotation;
                state.mass_kg = m_Body.mass;
                state.linear_velocity = WaterSystem.V(m_Body.linearVelocity);
                state.angular_velocity = WaterSystem.V(m_Body.angularVelocity);
                state.center_of_mass = WaterSystem.V(m_Body.worldCenterOfMass);
                state.inertia = WaterSystem.V(BodyAxisInertia(m_Body.inertiaTensor, m_Body.inertiaTensorRotation));
                return true;
            }

            public void Apply(in AgesWaterFloaterResult r)
            {
                if (m_Body == null) return;
                m_Body.AddForce(WaterSystem.V(r.force), ForceMode.Force);
                m_Body.AddTorque(WaterSystem.V(r.torque), ForceMode.Force);
                m_Body.AddForce(WaterSystem.V(r.accel), ForceMode.Acceleration);
                m_Body.AddTorque(WaterSystem.V(r.angular_accel), ForceMode.Acceleration);
            }
        }

        /// <summary>The diagonal, about the body axes, of an inertia given in a rotated principal frame.</summary>
        public static Vector3 BodyAxisInertia(Vector3 principal, Quaternion principalRotation)
        {
            var x = principalRotation * Vector3.right;
            var y = principalRotation * Vector3.up;
            var z = principalRotation * Vector3.forward;
            return Vector3.Scale(x, x) * principal.x + Vector3.Scale(y, y) * principal.y + Vector3.Scale(z, z) * principal.z;
        }
    }
}
