// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Move;
using UnityEngine;

namespace Ages.Samples.Movement
{
    /// <summary>Drives a character along waypoints, so the playground shows itself off.</summary>
    [RequireComponent(typeof(AgesCharacterMotor))]
    public sealed class PlaygroundRoute : MonoBehaviour
    {
        [Serializable]
        public struct Point
        {
            public Vector3 position;
            [Tooltip("m/s; 0 = 3.")] public float speed;
            public bool crouch;
            public bool jump;
            [Tooltip("Dash on arrival.")] public bool dash;
            [Tooltip("Seconds to wait on arrival.")] public float wait;
        }

        public List<Point> points = new List<Point>();
        [Tooltip("Ticks before the route starts.")] public int delayTicks;
        public bool loop = true;
        public bool doubleJump;

        int _next, _ticks, _wait, _airTicks;
        AgesCharacterMotor _motor;

        AgesCharacterMotor Motor => _motor != null ? _motor : _motor = GetComponent<AgesCharacterMotor>();

        public void Restart() => _next = _ticks = _wait = _airTicks = 0;

        public void Tick()
        {
            var motor = Motor;
            if (!motor.IsRegistered || points.Count == 0) return;
            if (_ticks++ < delayTicks) return;
            _airTicks = motor.IsGrounded ? 0 : _airTicks + 1;
            if (doubleJump && _airTicks == 18) motor.Jump();
            if (_wait > 0)
            {
                _wait--;
                motor.Move(Vector3.zero);
                return;
            }
            if (_next >= points.Count)
            {
                if (!loop)
                {
                    motor.Move(Vector3.zero);
                    return;
                }
                _next = 0;
            }
            var point = points[_next];
            Vector3 to = point.position - motor.Position;
            to.y = 0;
            motor.Crouch(point.crouch);
            if (to.magnitude < 0.35f)
            {
                _next++;
                _wait = Mathf.RoundToInt(point.wait * 50f);
                if (point.jump)
                {
                    if (doubleJump) motor.MultiJump(1, 5.5f);
                    motor.Jump();
                }
                if (point.dash) motor.Dash(motor.transform.forward * 18f, 0.2f);
                return;
            }
            motor.MoveVelocity(to.normalized * (point.speed > 0 ? point.speed : 3f));
        }
    }
}
