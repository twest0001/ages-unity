// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every VSM batch check in one Unity run (graphics on):
//   -executeMethod Ages.Shadows.Editor.Tests.VsmAcceptance.Run
// Runs the page pipeline validator (track B), the caster validator (track D)
// and the acceptance validator (this assembly), in that order, then exits.
// Read the AGES-PASS / AGES-FAIL lines; "AGES-ACCEPTANCE failures N" sums them.
using System;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace Ages.Shadows.Editor.Tests
{
    public static class VsmAcceptance
    {
        public static void Run()
        {
            int failures = 0;
            failures += Invoke("Ages.Shadows.Tests.Gpu.VsmGpuValidator", "Execute");
            // The caster checks build their own VG scene and expect no other VG
            // instances, so they run before the acceptance scene is loaded.
            // No video frames here: the caster video is recorded on its own.
            Type("Ages.Shadows.Tests.Casters.CasterValidator")?.GetField("WriteFrames")?.SetValue(null, false);
            failures += Invoke("Ages.Shadows.Tests.Casters.CasterValidator", "Execute");
            failures += VsmValidator.Execute();
            Debug.Log($"AGES-ACCEPTANCE failures {failures}");
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        // "Namespace.Type, Assembly": the validators live in assemblies this one does not reference.
        static Type Type(string name) => System.Type.GetType(name + ", " + name.Substring(0, name.LastIndexOf('.')));

        static int Invoke(string type, string method)
        {
            var t = Type(type);
            if (t == null)
            {
                Debug.Log($"AGES-FAIL {type} not found");
                return 1;
            }
            try { return (int)t.GetMethod(method, BindingFlags.Public | BindingFlags.Static).Invoke(null, null); }
            catch (Exception e)
            {
                Debug.Log($"AGES-FAIL {type}.{method}: {e}");
                return 1;
            }
        }
    }
}
