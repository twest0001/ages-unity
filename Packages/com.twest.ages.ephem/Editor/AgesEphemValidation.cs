// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch validator: -executeMethod Ages.Ephem.Editor.AgesEphemValidation.Run
using System;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Ephem.Editor
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesEphemValidation
    {
        static int s_Failures, s_Errors;

        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Runs every item and returns the number that failed.</summary>
        public static int Check()
        {
            s_Failures = 0;
            s_Errors = 0;
            Application.logMessageReceived += Count;
            try
            {
                Item("library", EphemSystem.TryOpen);
                Item("layouts", Layouts);
                Item("day_and_night", DayAndNight);
                Item("modifier", Modifier);
            }
            finally { Application.logMessageReceived -= Count; }
            Item("no_errors", () => s_Errors == 0);
            return s_Failures;
        }

        static void Count(string message, string stack, LogType type)
        {
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) s_Errors++;
        }

        static void Item(string name, Func<bool> check)
        {
            bool ok = false;
            try { ok = check(); }
            catch (Exception e) { Debug.LogException(e); }
            if (!ok) s_Failures++;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} ephem {name}");
        }

        static bool Layouts()
        {
            foreach (var (name, type, size) in AgesEphemH.Structs)
                if (size != 0 && UnsafeUtility.SizeOf(type) != size)
                {
                    Debug.LogError($"{name}: C# {UnsafeUtility.SizeOf(type)} bytes, C {size}");
                    return false;
                }
            return true;
        }

        // A scene with one world at latitude 45 on the June solstice.
        static AgesEphemWorld Scene(out AgesDayProfile profile)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            profile = ScriptableObject.CreateInstance<AgesDayProfile>();
            var root = new GameObject("Day Cycle");
            var world = root.AddComponent<AgesEphemWorld>();
            world.profile = profile;
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            world.sunLight = sun;
            return world;
        }

        static bool DayAndNight()
        {
            var world = Scene(out _);
            world.previewHour = 12;
            world.Tick(0);
            bool noon = world.IsReady && world.SunDirection.y > 0.8f && world.sunLight.transform.forward.y < -0.8f;
            world.previewHour = 0;
            world.Tick(0);
            return noon && world.SunDirection.y < 0 && world.sunLight.intensity < 1e-3f;
        }

        static bool Modifier()
        {
            var world = Scene(out var profile);
            profile.channels.Add(new DayChannel { name = "fog", curve = AnimationCurve.Constant(0, 24, 1) });
            profile.MarkChanged();
            world.Tick(0);
            if (!world.TrySample("fog", out float before)) return false;
            var modifier = new GameObject("Modifier").AddComponent<AgesDayModifier>();
            modifier.mode = DayModifierMode.Global;
            modifier.overrides.Add(new DayOverride { channel = "fog", value = 5 });
            world.Tick(0);
            return world.TrySample("fog", out float after) && Mathf.Abs(before - 1) < 1e-3f && Mathf.Abs(after - 5) < 1e-3f;
        }
    }
}
