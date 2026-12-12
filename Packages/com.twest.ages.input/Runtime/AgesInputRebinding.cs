// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.Controls;

namespace Ages.InputMapping
{
    /// <summary>
    /// "Press a key": waits for the next key of a device class and rebinds one slot
    /// of a player to it. Polled once per input update.
    /// </summary>
    public sealed class AgesInputRebinding
    {
        public readonly AgesPlayerInput Player;
        public readonly string MappableName;
        public readonly int Slot;
        public readonly uint DeviceClass;
        /// <summary>Pressing this key gives up.</summary>
        public string CancelKey = "keyboard/escape";
        public bool Active { get; private set; } = true;

        readonly Action<string> _done;
        int _skip = 1; // the press that opened the screen

        AgesInputRebinding(AgesPlayerInput player, string mappableName, int slot, uint deviceClass, Action<string> done)
        {
            Player = player;
            MappableName = mappableName;
            Slot = slot;
            DeviceClass = deviceClass;
            _done = done;
        }

        /// <param name="done">The new key path, or null if cancelled.</param>
        public static AgesInputRebinding Listen(AgesPlayerInput player, string mappableName, int slot,
            uint deviceClass, Action<string> done)
        {
            player.Rebinding?.Cancel();
            return player.Rebinding = new AgesInputRebinding(player, mappableName, slot, deviceClass, done);
        }

        public void Cancel() => Finish(null);

        internal void Poll()
        {
            if (!Active) return;
            if (_skip > 0)
            {
                _skip--;
                return;
            }
            const uint classes = InputKeys.Gamepad | InputKeys.Touch | InputKeys.Gesture;
            foreach (var key in InputKeys.All)
            {
                // Pointer motion and single axes of a stick are not rebind targets.
                if ((key.Flags & InputKeys.Delta) != 0 || key.Control.EndsWith("/x") || key.Control.EndsWith("/y"))
                    continue;
                if (!Pressed(Player.Reader.DeviceFor(key.Device), key)) continue;
                if (key.Path == CancelKey)
                {
                    Finish(null);
                    return;
                }
                if ((key.Flags & classes) != DeviceClass) continue;
                Player.SetRemap(MappableName, Slot, key.Path);
                Finish(key.Path);
                return;
            }
        }

        static bool Pressed(InputDevice device, in InputKey key)
        {
            var control = device?.TryGetChildControl(key.Control);
            if (control is ButtonControl b) return b.wasPressedThisFrame;
            if (control is Vector2Control v) return v.ReadUnprocessedValue().sqrMagnitude > 0.25f;
            return control is InputControl<float> f && Math.Abs(f.ReadUnprocessedValue()) > 0.5f;
        }

        void Finish(string path)
        {
            if (!Active) return;
            Active = false;
            if (Player.Rebinding == this) Player.Rebinding = null;
            _done?.Invoke(path);
        }
    }
}
