// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using UnityEditor;
using UnityEngine;

namespace Ages.Hair.Editor
{
    /// <summary>
    /// -executeMethod Ages.Hair.Editor.AgesHairValidators.RunAll prints one
    /// AGES-PASS or AGES-FAIL line per check and exits non-zero on a failure.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesHairValidators
    {
        static int s_Failures;

        public static void RunAll()
        {
            int failures = Run();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>The checks without the exit; returns the number of failures.</summary>
        public static int Run()
        {
            s_Failures = 0;
            Check("hair.library", () => { if (!HairSystem.TryOpen()) throw new Exception(HairSystem.Error); });
            Check("hair.cook_and_instance", CookAndInstance);
            Debug.Log(s_Failures == 0 ? "AGES-PASS hair unity: all checks" : $"AGES-FAIL hair unity: {s_Failures} check(s)");
            return s_Failures;
        }

        static void Check(string name, Action body)
        {
            try
            {
                body();
                Debug.Log($"AGES-PASS {name}");
            }
            catch (Exception e)
            {
                s_Failures++;
                Debug.Log($"AGES-FAIL {name}: {e.Message}");
            }
        }

        static unsafe void CookAndInstance()
        {
            var mesh = Resources.GetBuiltinResource<Mesh>("Cube.fbx");
            var groom = HairGenerator.Grow(mesh, 64, 0.2f, 8, 1);
            try
            {
                groom.Cook();
                if (groom.Cooked == null || groom.Cooked.Length == 0) throw new Exception("nothing was cooked");
                var handle = HairSystem.Handle;
                var api = handle.Api;
                const ulong id = ulong.MaxValue - 1;
                fixed (byte* p = groom.Cooked)
                    AgesCore.Check(api.asset_register(handle.Context, id, p, (ulong)groom.Cooked.Length), "asset_register");
                AgesHairInstance instance;
                var desc = new AgesHairInstanceDesc
                {
                    size = (uint)sizeof(AgesHairInstanceDesc), version = AgesHairH.AGES_HAIR_STRUCT_VERSION, groom = id,
                };
                AgesCore.Check(api.instance_create(handle.Context, &desc, &instance), "instance_create");
                AgesCore.Check(api.instance_destroy(handle.Context, instance), "instance_destroy");
                AgesCore.Check(api.asset_unregister(handle.Context, id), "asset_unregister");
            }
            finally { UnityEngine.Object.DestroyImmediate(groom); }
        }
    }
}
