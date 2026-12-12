// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#if AGES_VEHICLES_INPUTSYSTEM
using UnityEngine;
using UnityEngine.InputSystem;

namespace Ages.Vehicles
{
    /// <summary>
    /// Keyboard and gamepad driving with the Input System package.
    /// Keyboard: W/S or arrows throttle and brake, A/D steer, Space handbrake, E/Q shift,
    /// R reset, numpad 8/2 pitch, 4/6 roll. Gamepad: triggers, left stick, A handbrake,
    /// bumpers shift, Y reset, right stick pitch and roll.
    /// </summary>
    [AddComponentMenu("AGES/Vehicles/Vehicle Input (Input System)")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/AgesVehicleInputSystem.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class AgesVehicleInputSystem : MonoBehaviour
    {
        [Tooltip("Empty: the vehicle on this GameObject.")] public AgesWheeledVehicle vehicle;
        [Tooltip("Input below this stick deflection, 0 to 0.5, counts as zero; higher ignores more drift.")]
        [Range(0, 0.5f)] public float stickDeadZone = 0.12f;
        [Tooltip("Read the keyboard.")]
        public bool useKeyboard = true;
        [Tooltip("Read the gamepad.")]
        public bool useGamepad = true;

        void Update()
        {
            var v = vehicle != null ? vehicle : vehicle = GetComponent<AgesWheeledVehicle>();
            if (v == null) return;
            float throttle = 0, brake = 0, steer = 0, handbrake = 0, pitch = 0, roll = 0;
            var keys = useKeyboard ? Keyboard.current : null;
            if (keys != null)
            {
                throttle = Axis(keys.wKey, keys.upArrowKey);
                brake = Axis(keys.sKey, keys.downArrowKey);
                steer = Axis(keys.dKey, keys.rightArrowKey) - Axis(keys.aKey, keys.leftArrowKey);
                handbrake = keys.spaceKey.isPressed ? 1 : 0;
                pitch = (keys.numpad8Key.isPressed ? 1 : 0) - (keys.numpad2Key.isPressed ? 1 : 0);
                roll = (keys.numpad6Key.isPressed ? 1 : 0) - (keys.numpad4Key.isPressed ? 1 : 0);
                if (keys.eKey.wasPressedThisFrame) v.ShiftUp();
                if (keys.qKey.wasPressedThisFrame) v.ShiftDown();
                if (keys.rKey.wasPressedThisFrame) Respawn(v);
            }
            var pad = useGamepad ? Gamepad.current : null;
            if (pad != null)
            {
                throttle = Mathf.Max(throttle, pad.rightTrigger.ReadValue());
                brake = Mathf.Max(brake, pad.leftTrigger.ReadValue());
                var stick = pad.leftStick.ReadValue();
                if (Mathf.Abs(stick.x) > stickDeadZone) steer = stick.x;
                var right = pad.rightStick.ReadValue();
                if (Mathf.Abs(right.y) > stickDeadZone) pitch = right.y;
                if (Mathf.Abs(right.x) > stickDeadZone) roll = right.x;
                if (pad.buttonSouth.isPressed) handbrake = 1;
                if (pad.rightShoulder.wasPressedThisFrame) v.ShiftUp();
                if (pad.leftShoulder.wasPressedThisFrame) v.ShiftDown();
                if (pad.buttonNorth.wasPressedThisFrame) Respawn(v);
            }
            v.Throttle = throttle;
            v.Brake = brake;
            v.Steering = Mathf.Clamp(steer, -1, 1);
            v.Handbrake = handbrake;
            v.Pitch = pitch;
            v.Roll = roll;
            v.Yaw = steer;
        }

        static float Axis(UnityEngine.InputSystem.Controls.KeyControl a, UnityEngine.InputSystem.Controls.KeyControl b) =>
            a.isPressed || b.isPressed ? 1 : 0;

        static void Respawn(AgesWheeledVehicle v)
        {
            var t = v.transform;
            v.Teleport(t.position + Vector3.up, Quaternion.Euler(0, t.eulerAngles.y, 0));
        }
    }
}
#endif
