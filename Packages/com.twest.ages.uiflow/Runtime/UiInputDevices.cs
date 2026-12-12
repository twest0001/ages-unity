// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.Controls;

namespace Ages.UiFlow
{
    /// <summary>Polls the current Input System devices into one player's canonical key ids.</summary>
    sealed class UiInputDevices
    {
        const float StickThreshold = 0.5f;

        static readonly string[] PadNames =
        {
            "pad/south", "pad/east", "pad/west", "pad/north", "pad/start", "pad/select",
            "pad/leftShoulder", "pad/rightShoulder", "pad/leftTrigger", "pad/rightTrigger",
            "pad/dpadUp", "pad/dpadDown", "pad/dpadLeft", "pad/dpadRight",
            "pad/leftStickPress", "pad/rightStickPress",
        };

        readonly AgesUiFlowPlayer m_Player;
        Gamepad m_Pad;

        public UiInputDevices(AgesUiFlowPlayer player) => m_Player = player;

        public void Poll()
        {
            var keyboard = Keyboard.current;
            if (keyboard != null)
                foreach (var key in keyboard.allKeys)
                {
                    if (key == null) continue;
                    if (key.wasPressedThisFrame) m_Player.SendKey("kb/" + key.name, UiInputType.KeyboardAndMouse, true);
                    if (key.wasReleasedThisFrame) m_Player.SendKey("kb/" + key.name, UiInputType.KeyboardAndMouse, false);
                }

            var mouse = Mouse.current;
            if (mouse != null)
            {
                Button("mouse/left", mouse.leftButton, UiInputType.KeyboardAndMouse);
                Button("mouse/right", mouse.rightButton, UiInputType.KeyboardAndMouse);
                Button("mouse/middle", mouse.middleButton, UiInputType.KeyboardAndMouse);
                float moved = mouse.delta.ReadValue().magnitude;
                if (moved > 0) m_Player.SendPointer(UiInputType.KeyboardAndMouse, moved);
            }

            var pad = Gamepad.current;
            if (pad != null)
            {
                if (pad != m_Pad)
                {
                    m_Pad = pad;
                    m_Player.SendHardware(pad.layout);
                }
                ButtonControl[] buttons =
                {
                    pad.buttonSouth, pad.buttonEast, pad.buttonWest, pad.buttonNorth, pad.startButton, pad.selectButton,
                    pad.leftShoulder, pad.rightShoulder, pad.leftTrigger, pad.rightTrigger,
                    pad.dpad.up, pad.dpad.down, pad.dpad.left, pad.dpad.right,
                    pad.leftStickButton, pad.rightStickButton,
                };
                for (int i = 0; i < buttons.Length; i++) Button(PadNames[i], buttons[i], UiInputType.Gamepad);
                float stick = UnityEngine.Mathf.Max(pad.leftStick.ReadValue().magnitude, pad.rightStick.ReadValue().magnitude);
                if (stick > StickThreshold) m_Player.SendPointer(UiInputType.Gamepad, stick);
            }

            var touch = Touchscreen.current;
            if (touch != null && touch.primaryTouch.press.wasPressedThisFrame)
                m_Player.SendPointer(UiInputType.Touch, 1f);
        }

        void Button(string name, ButtonControl button, UiInputType type)
        {
            if (button.wasPressedThisFrame) m_Player.SendKey(name, type, true);
            if (button.wasReleasedThisFrame) m_Player.SendKey(name, type, false);
        }
    }
}
