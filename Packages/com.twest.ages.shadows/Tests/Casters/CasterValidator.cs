// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Batch-mode acceptance of the caster backends:
//   -executeMethod Ages.Shadows.Tests.Casters.CasterValidator.Run   (graphics on)
// When every correctness check passes it also writes the video frames to
// Logs/AgesVsmFrames.
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.Shadows.Tests.Casters
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class CasterValidator
    {
        static readonly List<string> s_Notes = new List<string>();

        /// <summary>Set by the large quad check for the timing check.</summary>
        public static double LargeQuadMs;
        const string TimingCheck = "large triangles under 4 ms";

        sealed class Failed : Exception
        {
            public Failed(string message) : base(message) { }
        }

        public static void Require(bool condition, string message)
        {
            if (!condition)
                throw new Failed(message);
        }

        public static void Note(string text) => s_Notes.Add(text);

        /// <summary>Write the video frames after a clean pass (the combined run turns this off).</summary>
        public static bool WriteFrames = true;

        public static void Run()
        {
            int failed = Execute();
            if (Application.isBatchMode)
                EditorApplication.Exit(failed == 0 ? 0 : 1);
        }

        /// <summary>Every check without exiting (for a combined run); returns the failure count.</summary>
        public static int Execute()
        {
            var checks = new (string name, Action run)[]
            {
                ("records match the contract sizes", () => Require(AgesVsmConstants.CheckGpuRecordLayouts(), "size mismatch")),
                ("backend is found by name", BackendsAreFound),
                ("cluster sync", ClusterCasterTests.SyncKeepsUnchangedCasters),
                ("cluster raster matches the CPU reference", ClusterCasterTests.StubRasterMatchesReference),
                ("large triangles go through tiles", ClusterCasterTests.LargeQuadTiles),
                (TimingCheck, ClusterCasterTests.LargeQuadTime),
                ("orthographic LOD cut", ClusterCasterTests.OrthographicLodCut),
                ("cache discipline", ClusterCasterTests.CacheDiscipline),
                ("mesh sync follows the renderers", MeshCasterTests.SyncFollowsRenderers),
                ("mesh cube matches the cluster path", MeshCasterTests.CubeMatchesClusterPath),
                ("skinned mesh matches the CPU reference", MeshCasterTests.SkinnedMatchesCpu),
                ("mesh cache discipline", MeshCasterTests.CacheDiscipline),
                ("RecordRaster in a URP frame", RenderGraphTests.RecordRasterInAUrpFrame),
            };
            int failed = 0, wrong = 0;
            LargeQuadMs = 0;
            foreach (var (name, run) in checks)
            {
                s_Notes.Clear();
                try
                {
                    run();
                    Debug.Log($"AGES-PASS {name}");
                }
                catch (Exception e)
                {
                    failed++;
                    if (name != TimingCheck) wrong++;
                    Debug.Log($"AGES-FAIL {name}: {(e is Failed ? e.Message : e.ToString())}");
                }
                foreach (var note in s_Notes)
                    Debug.Log($"AGES-NOTE {name}: {note}");
            }
            Debug.Log($"AGES-RESULT casters: {checks.Length - failed}/{checks.Length} passed");
            // Video frames come from the same run, once every result is right.
            if (wrong == 0 && WriteFrames && Application.isBatchMode)
            {
                try
                {
                    CasterVideo.Frames("Logs/AgesVsmFrames");
                    Debug.Log("AGES-PASS video frames");
                }
                catch (Exception e)
                {
                    failed++;
                    Debug.Log($"AGES-FAIL video frames: {e}");
                }
            }
            return failed;
        }

        static void BackendsAreFound()
        {
            var found = AgesVsmBackends.CreateCasterBackends();
            var names = string.Join(", ", Array.ConvertAll(found, b => b.GetType().Name));
            foreach (var b in found)
                b.Dispose();
            Require(names.Contains("AgesVsmClusterCasters") && names.Contains("AgesVsmMeshCasters"), $"found: {names}");
            Note(names);
        }
    }
}
