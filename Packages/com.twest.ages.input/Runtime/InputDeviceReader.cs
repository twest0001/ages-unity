// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.Controls;

namespace Ages.InputMapping
{
    /// <summary>
    /// Turns the state of the controls a player has mapped into library key events.
    /// Values are read unprocessed, so Input System dead zones are not applied twice;
    /// a press and release inside one frame are both reported.
    /// </summary>
    public sealed unsafe class InputDeviceReader
    {
        sealed class Tracked
        {
            public InputKey Key;
            public InputDevice Device;
            public InputControl Control;
            public bool Down;
            public Vector2 Last;
        }

        /// <summary>Devices this player owns; empty = the current device of each kind.</summary>
        public readonly List<InputDevice> Devices = new List<InputDevice>();

        readonly Dictionary<uint, Tracked> _keys = new Dictionary<uint, Tracked>();

        public void SetKeys(HashSet<uint> ids)
        {
            var drop = new List<uint>();
            foreach (var k in _keys.Keys)
                if (!ids.Contains(k)) drop.Add(k);
            foreach (var k in drop) _keys.Remove(k);
            foreach (var id in ids)
                if (!_keys.ContainsKey(id) && InputKeys.TryGet(id, out var key))
                    _keys.Add(id, new Tracked { Key = key });
        }

        /// <summary>Forget what was down (after a flush).</summary>
        public void Reset()
        {
            foreach (var t in _keys.Values)
            {
                t.Down = false;
                t.Last = Vector2.zero;
            }
        }

        public InputDevice DeviceFor(string kind)
        {
            foreach (var d in Devices)
                if (Matches(d, kind)) return d;
            if (Devices.Count > 0) return null;
            switch (kind)
            {
                case "keyboard": return Keyboard.current;
                case "mouse": return Mouse.current;
                case "gamepad": return Gamepad.current;
                case "joystick": return Joystick.current;
                case "touchscreen": return Touchscreen.current;
                default: return null;
            }
        }

        static bool Matches(InputDevice d, string kind) =>
            kind == "keyboard" ? d is Keyboard : kind == "mouse" ? d is Mouse : kind == "gamepad" ? d is Gamepad :
            kind == "joystick" ? d is Joystick : kind == "touchscreen" && d is Touchscreen;

        internal void Read(List<AgesInputKeyEvent> into)
        {
            foreach (var t in _keys.Values)
            {
                var device = DeviceFor(t.Key.Device);
                if (device != t.Device || (t.Control != null && !t.Control.device.added))
                {
                    t.Device = device;
                    t.Control = device?.TryGetChildControl(t.Key.Control);
                }
                bool button = t.Key.ValueType == InputValueType.Bool && (t.Key.Flags & InputKeys.Analog) == 0;
                if (button) ReadButton(t, t.Control as ButtonControl, into);
                else ReadAxis(t, into);
            }
        }

        static void ReadButton(Tracked t, ButtonControl b, List<AgesInputKeyEvent> into)
        {
            bool now = b != null && b.isPressed;
            bool pressed = b != null && b.wasPressedThisFrame;
            bool released = b != null && b.wasReleasedThisFrame;
            if (!t.Down && now) pressed = true;   // held since before it was polled
            if (t.Down && !now) released = true;  // device gone or changed
            if (pressed && released && now)
            {
                into.Add(Event(t.Key.Id, 1, default));
                into.Add(Event(t.Key.Id, 0, new Vector2(1, 0)));
            }
            else
            {
                if (pressed) into.Add(Event(t.Key.Id, 0, new Vector2(1, 0)));
                if (released) into.Add(Event(t.Key.Id, 1, default));
            }
            t.Down = now;
        }

        static void ReadAxis(Tracked t, List<AgesInputKeyEvent> into)
        {
            Vector2 v = Vector2.zero;
            if (t.Control is Vector2Control v2) v = v2.ReadUnprocessedValue();
            else if (t.Control is InputControl<float> f) v.x = f.ReadUnprocessedValue();
            if ((t.Key.Flags & InputKeys.Delta) != 0)
            {
                if (v != Vector2.zero) into.Add(Event(t.Key.Id, 2, v));
            }
            else if (v.x != t.Last.x || v.y != t.Last.y)
            {
                into.Add(Event(t.Key.Id, 2, v));
                t.Last = v;
            }
        }

        // kind: AGES_INPUT_EVENT_PRESS 0, RELEASE 1, VALUE 2.
        static AgesInputKeyEvent Event(uint key, uint kind, Vector2 v)
        {
            var e = new AgesInputKeyEvent { key_id = key, kind = kind };
            e.value[0] = v.x;
            e.value[1] = v.y;
            return e;
        }
    }
}
