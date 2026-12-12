// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorTools;
using UnityEditor;
using UnityEngine;

namespace Ages.Audiograph.Tests
{
    /// <summary>
    /// The C# bindings are what scripts/gen_bindings.py makes of the headers now,
    /// and their struct layouts match gcc:
    ///   -executeMethod Ages.Audiograph.Tests.ValidateBindings.Run
    /// </summary>
    public static class ValidateBindings
    {
        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Run the checks and print the result line; returns the number of failures.</summary>
        public static int Check()
        {
            string output = BindingLayoutCheck.Run("python3", "scripts/gen_bindings.py --check",
                SystemPaths.ProjectRoot, out int code);
            var layout = BindingLayoutCheck.Check();
            bool ok = code == 0 && layout.Problems.Count == 0 && layout.Structs > 0;
            Debug.Log((ok ? "AGES-PASS" : "AGES-FAIL") + " audiograph bindings | " +
                      $"{output.Trim().Replace("\n", "; ")}; {layout.Structs} structs, {layout.Fields} fields match gcc " +
                      string.Join("; ", layout.Problems));
            return ok ? 0 : 1;
        }
    }
}
