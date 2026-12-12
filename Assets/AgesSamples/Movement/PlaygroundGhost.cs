// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Move;
using UnityEngine;

namespace Ages.Samples.Movement
{
    /// <summary>
    /// Hot swap mid-jump. First a jump is recorded; then the same jump runs again
    /// while the library is swapped at its highest point. The recording is shown as
    /// a ghost and every tick is compared bit for bit.
    /// </summary>
    public sealed class PlaygroundGhost : MonoBehaviour
    {
        public enum Phase { Idle, Recording, Comparing, Done }

        public AgesCharacterMotor jumper;
        public Transform ghost;
        public int ticks = 110;
        public Vector3 ghostOffset = new Vector3(0, 0, 1.2f);
        public Vector3 velocity = new Vector3(3f, 0, 0);

        public Phase State { get; private set; }
        public string Result { get; private set; } = "";
        public bool Identical { get; private set; }
        /// <summary>Set by whoever can swap the library (editor only). Called at the apex.</summary>
        public Action swap;

        readonly List<Vector3> _positions = new List<Vector3>();
        readonly List<Vector3> _velocities = new List<Vector3>();
        Vector3 _start;
        int _tick, _apex, _first;

        public void Begin()
        {
            if (jumper == null || State == Phase.Recording || State == Phase.Comparing) return;
            _positions.Clear();
            _velocities.Clear();
            _start = jumper.transform.position;
            _first = -1;
            Result = "recording the ghost";
            State = Phase.Recording;
            Respawn();
        }

        // A fresh character each run, so both start from exactly the same state.
        void Respawn()
        {
            var world = jumper.world;
            world.Remove(jumper);
            jumper.transform.SetPositionAndRotation(_start, Quaternion.identity);
            world.Add(jumper);
            _tick = 0;
        }

        public void BeforeTick()
        {
            if (State != Phase.Recording && State != Phase.Comparing) return;
            jumper.MoveVelocity(_tick < ticks - 20 ? velocity : Vector3.zero);
            if (_tick == 10) jumper.Jump();
            if (State == Phase.Comparing && _tick == _apex)
            {
                swap?.Invoke();
                Result = "swapped at the apex, comparing";
            }
        }

        public void AfterTick()
        {
            if (State != Phase.Recording && State != Phase.Comparing) return;
            if (State == Phase.Recording)
            {
                _positions.Add(jumper.Position);
                _velocities.Add(jumper.Velocity);
            }
            else if (_first < 0 && (!Same(_positions[_tick], jumper.Position) || !Same(_velocities[_tick], jumper.Velocity)))
                _first = _tick;
            if (ghost != null) ghost.position = _positions[_tick] + ghostOffset;
            if (++_tick < ticks) return;

            if (State == Phase.Recording)
            {
                _apex = 0;
                for (int i = 1; i < _positions.Count; i++)
                    if (_positions[i].y > _positions[_apex].y) _apex = i;
                Result = "ghost recorded, jumping again";
                State = Phase.Comparing;
                Respawn();
                return;
            }
            Identical = _first < 0;
            Result = Identical ? $"{ticks} ticks bit-identical to the ghost" : $"differs from the ghost at tick {_first}";
            State = Phase.Done;
            jumper.Move(Vector3.zero);
        }

        static bool Same(Vector3 a, Vector3 b) =>
            BitConverter.SingleToInt32Bits(a.x) == BitConverter.SingleToInt32Bits(b.x) &&
            BitConverter.SingleToInt32Bits(a.y) == BitConverter.SingleToInt32Bits(b.y) &&
            BitConverter.SingleToInt32Bits(a.z) == BitConverter.SingleToInt32Bits(b.z);
    }
}
