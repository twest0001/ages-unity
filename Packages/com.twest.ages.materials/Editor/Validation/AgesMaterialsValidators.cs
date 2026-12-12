// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;

namespace Ages.Materials.Editor
{
    /// <summary>
    /// Batch: -executeMethod Ages.Materials.Editor.AgesMaterialsValidators.Run. Prints one
    /// AGES-PASS or AGES-FAIL line per check and exits non-zero on a failure. The picture
    /// checks of DESIGN section 7 are still to be written.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesMaterialsValidators
    {
        static int s_Failures;

        [MenuItem("Tools/AGES/Materials/Validate")]
        public static void Run()
        {
            int failures = RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Runs every check and returns the number that failed.</summary>
        public static unsafe int RunChecks()
        {
            s_Failures = 0;
            foreach (var (name, type, size) in AgesMaterialsH.Structs)
                if (size != 0) Check($"materials layout {name}", Marshal.SizeOf(type) == size);

            bool available = MaterialsSystem.TryGet(out _, out _);
            Check("materials library loads", available);
            if (available)
                foreach (var guid in AssetDatabase.FindAssets("t:AgesLayeredMaterial"))
                {
                    string path = AssetDatabase.GUIDToAssetPath(guid);
                    var material = AssetDatabase.LoadAssetAtPath<AgesLayeredMaterial>(path);
                    string error = AgesMaterialCompiler.Compile(material);
                    Check($"materials compile {path}", error == null, error);
                }

            Debug.Log(s_Failures == 0 ? "AGES-PASS materials unity: all checks"
                                      : $"AGES-FAIL materials unity: {s_Failures} check(s)");
            return s_Failures;
        }

        static void Check(string name, bool ok, string detail = null)
        {
            if (!ok) ++s_Failures;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} {name}" + (string.IsNullOrEmpty(detail) ? "" : $" ({detail})"));
        }
    }
}
