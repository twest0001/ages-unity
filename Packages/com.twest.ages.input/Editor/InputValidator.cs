// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch check of the binding:
//   Unity -batchmode -executeMethod Ages.InputMapping.Tests.InputValidator.Run
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.InputMapping.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class InputValidator
    {
        static bool s_Ok;

        public static void Run()
        {
            bool ok = RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>All checks; true when every one passed. Does not exit the editor.</summary>
        public static bool RunChecks()
        {
            s_Ok = true;
            Section("input.layout", Layout);
            Section("input.assets", Assets);
            Section("input.press", Press);
            Section("editor.audit", () => Expect(AgesEditorAudit.Print("com.twest.ages.input"), "audit"));
            Section("editor.windows", () => Expect(AgesWindowCapture.OpenEachWindow(), "windows"));
            return s_Ok;
        }

        static void Section(string name, Action body)
        {
            bool before = s_Ok;
            s_Ok = true;
            try { body(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                s_Ok = false;
            }
            Debug.Log((s_Ok ? "AGES-PASS " : "AGES-FAIL ") + name);
            s_Ok &= before;
        }

        static void Expect(bool condition, string what)
        {
            if (condition) return;
            Debug.LogError("[ages] input validator: " + what);
            s_Ok = false;
        }

        static void Layout()
        {
            foreach (var (name, type, size) in AgesInputH.Structs)
                if (size > 0) Expect(UnsafeUtility.SizeOf(type) == size, name + " size");
        }

        // Every modifier and trigger type, cooked and accepted by the library.
        static void Assets()
        {
            var chord = ScriptableObject.CreateInstance<AgesInputAction>();
            var action = ScriptableObject.CreateInstance<AgesInputAction>();
            action.valueType = InputValueType.Axis2D;
            foreach (var t in TypeCache.GetTypesDerivedFrom<InputModifierSettings>())
                if (!t.IsAbstract) action.modifiers.Add((InputModifierSettings)Activator.CreateInstance(t));
            var context = ScriptableObject.CreateInstance<AgesInputContext>();
            var mapping = new InputKeyMapping { action = action, key = "keyboard/w", mappableName = "Forward" };
            foreach (var t in TypeCache.GetTypesDerivedFrom<InputTriggerSettings>())
            {
                if (t.IsAbstract) continue;
                var trigger = (InputTriggerSettings)Activator.CreateInstance(t);
                if (trigger is ChordTrigger c) c.chordAction = chord;
                mapping.triggers.Add(trigger);
            }
            context.mappings.Add(mapping);
            context.profiles.Add(new InputKeyProfile
            {
                profile = "Left", mappings = new List<InputKeyMapping> { new InputKeyMapping { action = chord, key = "keyboard/j" } },
            });
            AgesInputSystem.Register(context); // throws if a blob is rejected
        }

        // One key press through the generated table.
        static void Press()
        {
            var action = ScriptableObject.CreateInstance<AgesInputAction>();
            var context = ScriptableObject.CreateInstance<AgesInputContext>();
            context.mappings.Add(new InputKeyMapping { action = action, key = "keyboard/space" });
            AgesInputSystem.Register(context);

            ref var api = ref AgesInputSystem.Handle.Api;
            void* ctx = AgesInputSystem.Handle.Context;
            AgesInputPlayer player;
            AgesCore.Check(api.player_create(ctx, &player), "player_create");
            try
            {
                AgesCore.Check(api.player_add_context(ctx, player, context.Id, 0, 0), "add_context");
                AgesCore.Check(api.update(ctx, 0.1f), "update");
                var e = new AgesInputKeyEvent { key_id = InputKeys.Id("keyboard/space"), kind = 0 };
                AgesCore.Check(api.player_submit(ctx, player, &e, 1), "submit");
                AgesCore.Check(api.update(ctx, 0.1f), "update");
                AgesInputActionState state;
                AgesCore.Check(api.action_state(ctx, player, action.Id, &state), "action_state");
                Expect(state.events == 3, $"press gave events {state.events}, expected started|triggered");
                Expect(state.value[0] == 1f, "press value");
            }
            finally { api.player_destroy(ctx, player); }
        }
    }
}
