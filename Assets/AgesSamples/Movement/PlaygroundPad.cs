// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Move;
using UnityEngine;

namespace Ages.Samples.Movement
{
    /// <summary>Launches or teleports whoever stands on it.</summary>
    public sealed class PlaygroundPad : MonoBehaviour
    {
        public enum Kind { Launch, Teleport }

        public Kind kind;
        public float radius = 0.8f;
        public Vector3 launchVelocity = new Vector3(0, 9, 4);
        public Transform destination;

        readonly HashSet<AgesCharacterMotor> _used = new HashSet<AgesCharacterMotor>();

        public void Check(AgesCharacterMotor motor)
        {
            Vector3 d = motor.Position - transform.position;
            bool inside = new Vector2(d.x, d.z).sqrMagnitude < radius * radius && d.y > 0 && d.y < 1.6f && motor.IsGrounded;
            if (!inside)
            {
                _used.Remove(motor);
                return;
            }
            if (!_used.Add(motor)) return;
            if (kind == Kind.Launch) motor.Launch(launchVelocity);
            else if (destination != null) motor.Teleport(destination.position);
        }
    }
}
