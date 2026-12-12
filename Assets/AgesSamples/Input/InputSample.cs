// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Add to an empty GameObject and press Play: move (WASD or left stick), jump,
// hold E to interact, and rebind jump. Everything is built in code.
using System.Collections.Generic;
using Ages.InputMapping;
using UnityEngine;

namespace Ages.Samples.InputMappingSample
{
    public sealed class InputSample : MonoBehaviour
    {
        AgesPlayerInput _player;
        AgesInputAction _move, _jump, _interact;
        int _jumps, _interactions;
        string _status = "";

        void Start()
        {
            _move = Action("Move", InputValueType.Axis2D);
            _move.accumulation = InputAccumulation.Sum;
            _jump = Action("Jump", InputValueType.Bool);
            _jump.triggers.Add(new PressedTrigger());
            _interact = Action("Interact", InputValueType.Bool);
            _interact.triggers.Add(new HoldTrigger { holdSeconds = 0.5f, oneShot = true });

            var context = ScriptableObject.CreateInstance<AgesInputContext>();
            context.name = "Sample";
            context.mappings = new List<InputKeyMapping>
            {
                Map(_move, "keyboard/w", "Forward", new SwizzleModifier()),
                Map(_move, "keyboard/s", "Back", new SwizzleModifier(), new NegateModifier()),
                Map(_move, "keyboard/a", "Left", new NegateModifier()),
                Map(_move, "keyboard/d", "Right"),
                Map(_move, "gamepad/leftStick", "", new DeadZoneModifier()),
                Map(_jump, "keyboard/space", "Jump"),
                Map(_jump, "gamepad/buttonSouth", "Jump"),
                Map(_interact, "keyboard/e", "Interact"),
                Map(_interact, "gamepad/buttonWest", "Interact"),
            };

            _player = gameObject.AddComponent<AgesPlayerInput>();
            _player.AddContext(context);
            _player.ActionEvent += OnAction;
        }

        static AgesInputAction Action(string name, InputValueType type)
        {
            var a = ScriptableObject.CreateInstance<AgesInputAction>();
            a.name = name;
            a.valueType = type;
            return a;
        }

        static InputKeyMapping Map(AgesInputAction action, string key, string name, params InputModifierSettings[] modifiers) =>
            new InputKeyMapping
            {
                action = action, key = key, mappableName = name,
                modifiers = new List<InputModifierSettings>(modifiers),
            };

        void OnAction(InputActionContext c)
        {
            if (c.Phase != InputPhase.Triggered) return;
            if (c.Action == _jump) _jumps++;
            if (c.Action == _interact) _interactions++;
        }

        void OnGUI()
        {
            if (_player == null) return;
            GUILayout.BeginArea(new Rect(10, 10, 420, 200), GUI.skin.box);
            GUILayout.Label($"Move {_player.ReadVector2(_move)}");
            GUILayout.Label($"Jumps {_jumps}   Interactions (hold E) {_interactions}");
            if (GUILayout.Button("Rebind jump (Escape cancels)"))
            {
                _status = "Press a key…";
                AgesInputRebinding.Listen(_player, "Jump", 0, 0, path => _status = path == null ? "Cancelled" : "Jump is " + path);
            }
            if (GUILayout.Button("Reset bindings")) _player.ResetRemaps();
            GUILayout.Label(_status);
            GUILayout.EndArea();
        }
    }
}
