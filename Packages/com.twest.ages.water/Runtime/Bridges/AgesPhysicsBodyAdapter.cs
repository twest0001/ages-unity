// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Physics;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>Lets AgesBuoyancy float an AgesBody.</summary>
    sealed class AgesPhysicsBodyAdapter : IWaterBodyAdapter
    {
        readonly AgesBody m_Body;
        AgesPhysicsBodyAdapter(AgesBody body) => m_Body = body;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
#endif
        static void Register() =>
            WaterBodyAdapters.Physics = go => go.TryGetComponent<AgesBody>(out var body) ? new AgesPhysicsBodyAdapter(body) : null;

        public bool TryRead(ref AgesWaterFloaterState state, out Vector3 position, out Quaternion rotation)
        {
            position = default;
            rotation = Quaternion.identity;
            if (m_Body == null || m_Body.Type != AgesBodyType.Dynamic) return false;
            if (!m_Body.TryGetState(out var pose) || !m_Body.TryGetInfo(out var info)) return false;
            var t = pose.transform;
            position = new Vector3(t.pos.x, t.pos.y, t.pos.z);
            rotation = new Quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w);
            state.mass_kg = info.mass;
            state.linear_velocity = pose.linear_velocity;
            state.angular_velocity = pose.angular_velocity;
            var com = position + rotation * new Vector3(info.center_of_mass.x, info.center_of_mass.y, info.center_of_mass.z);
            state.center_of_mass = new AgesVec3 { x = com.x, y = com.y, z = com.z };
            var q = info.inertia_rotation;
            var inertia = WaterBodyAdapters.BodyAxisInertia(new Vector3(info.inertia.x, info.inertia.y, info.inertia.z),
                                                            new Quaternion(q.x, q.y, q.z, q.w));
            state.inertia = new AgesVec3 { x = inertia.x, y = inertia.y, z = inertia.z };
            return true;
        }

        public void Apply(in AgesWaterFloaterResult r)
        {
            if (m_Body == null) return;
            m_Body.AddForce(new Vector3(r.force.x, r.force.y, r.force.z), ForceMode.Force);
            m_Body.AddTorque(new Vector3(r.torque.x, r.torque.y, r.torque.z), ForceMode.Force);
            m_Body.AddForce(new Vector3(r.accel.x, r.accel.y, r.accel.z), ForceMode.Acceleration);
            m_Body.AddTorque(new Vector3(r.angular_accel.x, r.angular_accel.y, r.angular_accel.z), ForceMode.Acceleration);
        }
    }
}
