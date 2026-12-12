// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Move
{
    /// <summary>
    /// A collider that moves on its own and carries whoever stands on it. Move it by
    /// script in FixedUpdate (or before the motion world steps); its pose is recorded
    /// every tick.
    /// </summary>
    [AddComponentMenu("AGES/Movement/Motion Body")]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/Body.png")]
    [HelpURL("Packages/com.twest.ages.move/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesMotionBody : MonoBehaviour
    {
        /// <summary>Every enabled body; all motion worlds see them.</summary>
        internal static readonly List<AgesMotionBody> All = new List<AgesMotionBody>();

        Vector3 _position;
        Quaternion _rotation;
        bool _sampled;

        public ulong Id => EntityId.ToULong(GetEntityId());
        public Vector3 Velocity { get; private set; }
        /// <summary>World rotation vector, rad/s.</summary>
        public Vector3 AngularVelocity { get; private set; }

        void OnEnable() => Register(this);

        void OnDisable() => Unregister(this);

        public static void Unregister(AgesMotionBody body)
        {
            All.Remove(body);
            body._sampled = false;
        }

        /// <summary>
        /// Enabled bodies register themselves in Play mode. Tools that step a world
        /// outside Play mode (tests, recorders) register theirs here.
        /// </summary>
        public static void Register(AgesMotionBody body)
        {
            if (!All.Contains(body)) All.Add(body);
        }

        internal AgesMoveBodyPose Sample(float dt)
        {
            Vector3 p = transform.position;
            Quaternion r = transform.rotation;
            Velocity = Vector3.zero;
            AngularVelocity = Vector3.zero;
            if (_sampled && dt > 0)
            {
                Velocity = (p - _position) / dt;
                (r * Quaternion.Inverse(_rotation)).ToAngleAxis(out float degrees, out Vector3 axis);
                if (degrees > 180f) degrees -= 360f;
                if (Mathf.Abs(degrees) > 1e-5f && !float.IsInfinity(axis.x)) AngularVelocity = axis * (degrees * Mathf.Deg2Rad / dt);
            }
            _position = p;
            _rotation = r;
            _sampled = true;
            return new AgesMoveBodyPose
            {
                body = Id, rotation = r.ToAges(), position = p.ToAges(), linear_velocity = Velocity.ToAges(),
                angular_velocity = AngularVelocity.ToAges(),
            };
        }
    }
}
