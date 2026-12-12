// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Rigvm.EditorTools.Tests
{
    /// <summary>
    /// -executeMethod Ages.Rigvm.EditorTools.Tests.RigVmValidator.Run
    /// Prints one AGES-PASS or AGES-FAIL line per check.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class RigVmValidator
    {
        static int s_Failures;

        public static void Run()
        {
            bool ok = Validate();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>The same checks without exiting, for a caller that goes on to do more in the same run.</summary>
        public static bool Validate()
        {
            s_Failures = 0;
            Check("library", () => RigVmLibrary.Handle.IsAttached);
            RigHierarchyAsset hierarchy = null;
            Check("hierarchy_cook", () =>
            {
                hierarchy = ScriptableObject.CreateInstance<RigHierarchyAsset>();
                hierarchy.elements.Add(new RigElement
                {
                    name = "root", kind = RigElementKind.Bone, parent = -1,
                    rotation = Quaternion.identity, scale = Vector3.one,
                });
                hierarchy.Cook();
                return hierarchy.Cooked.Length > 0;
            });
            Check("compile", () =>
            {
                var graph = new RigGraphBuilder();
                int solve = graph.Add("event.solve");
                int item = graph.Add("rig.item");
                graph.Set(item, "kind", (int)RigElementKind.Bone);
                graph.SetName(item, "name", "root");
                int set = graph.Add("rig.set_transform");
                graph.Link(solve, "then", set, "exec");
                graph.Link(item, "item", set, "item");
                graph.Set(set, "value", RigHierarchyAsset.ToAges(new Vector3(0, 1, 0), Quaternion.identity, Vector3.one));
                var messages = new List<string>();
                var program = graph.Compile(messages);
                foreach (var m in messages) Debug.Log("  " + m);
                return program != null && hierarchy != null && RigVmLibrary.Register(program) != 0;
            });
            if (!AgesEditorAudit.Print("com.twest.ages.rigvm")) s_Failures++;
            if (Application.isBatchMode) Check("editor_windows", AgesWindowCapture.OpenEachWindow);
            if (hierarchy != null) UnityEngine.Object.DestroyImmediate(hierarchy);
            return s_Failures == 0;
        }

        static void Check(string name, Func<bool> check)
        {
            bool ok = false;
            try { ok = check(); }
            catch (Exception e) { Debug.LogException(e); }
            if (!ok) s_Failures++;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} rigvm.{name}");
        }
    }
}
