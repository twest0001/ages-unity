// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Flesh.Editor
{
    /// <summary>
    /// Cooks and steps the generated sample and logs AGES-PASS / AGES-FAIL lines.
    /// Batch: -executeMethod Ages.Flesh.Editor.FleshValidator.Run
    /// </summary>
    public static class FleshValidator
    {
        [MenuItem("Tools/AGES/Flesh/Validate")]
        public static void Run()
        {
            int failed = RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(failed == 0 ? 0 : 1);
        }

        /// <summary>The checks without leaving the editor; returns the number that failed.</summary>
        public static int RunChecks()
        {
            var failures = new List<string>();
            SkinnedMeshRenderer skin = null;
            FleshAsset asset = null;
            try
            {
                skin = FleshSampleRig.Create("Flesh Validate");
                asset = ScriptableObject.CreateInstance<FleshAsset>();
                FleshBuilder.Build(asset, skin, 0.06f, 0.05f);
                Check(failures, "tetmesh", asset.TetCount > 100, $"{asset.TetCount} tetrahedra");
                Check(failures, "cook", asset.Cook(), asset.CookError);
                var first = asset.Cooked;
                asset.Cook();
                Check(failures, "cook.deterministic", FleshSystem.HashBytes(first) == FleshSystem.HashBytes(asset.Cooked), "recook");

                var body = skin.gameObject.AddComponent<FleshBody>();
                body.asset = asset;
                using (var scheduler = new FleshScheduler())
                {
                    scheduler.Add(body);
                    for (int i = 0; i < 60; i++)
                    {
                        if (i == 30) skin.bones[1].localRotation = Quaternion.Euler(0, 0, 60);
                        scheduler.Step(1f / 60f);
                    }
                    Check(failures, "step", body.Error == null, body.Error);
                    var bounds = body.RenderBounds;
                    Check(failures, "deform", bounds.size.y > 0.5f && bounds.size.y < 2f, $"bounds {bounds.size}");
                }
            }
            catch (Exception e)
            {
                Check(failures, "run", false, e.ToString());
            }
            finally
            {
                if (skin) Object.DestroyImmediate(skin.gameObject);
                if (asset) Object.DestroyImmediate(asset);
            }
            return failures.Count;
        }

        static void Check(List<string> failures, string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS flesh.{name}");
            else
            {
                failures.Add(name);
                Debug.LogError($"AGES-FAIL flesh.{name}: {detail}");
            }
        }
    }
}
