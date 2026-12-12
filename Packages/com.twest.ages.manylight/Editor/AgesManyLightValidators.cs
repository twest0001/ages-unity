// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Batch checks of the CPU side: record sizes against the C header, and the
// managed frame source's previous-frame mapping. Prints AGES-PASS / AGES-FAIL.
//   -executeMethod Ages.ManyLight.Editor.AgesManyLightValidators.Run
using System;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;

namespace Ages.ManyLight.Editor
{
    public static class AgesManyLightValidators
    {
        public static void Run()
        {
            int failures = RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Runs every check and returns how many failed.</summary>
        public static int RunChecks()
        {
            int failures = 0;
            failures += Check("manylight.layouts", Layouts);
            failures += Check("manylight.quality", Quality);
            failures += Check("manylight.frame_source", FrameSource);
            return failures;
        }

        static int Check(string name, Action test)
        {
            try
            {
                test();
                Debug.Log("AGES-PASS " + name);
                return 0;
            }
            catch (Exception e)
            {
                Debug.LogError($"AGES-FAIL {name}: {e.Message}");
                return 1;
            }
        }

        static void Expect(bool condition, string what)
        {
            if (!condition) throw new Exception(what);
        }

        static void Layouts()
        {
            Expect(Marshal.SizeOf<AgesManyLightGpuConstants>() == AgesManyLightGpuConstants.Size, "constants size");
            Expect(Marshal.SizeOf<AgesManyLightGpuLight>() == AgesManyLightGpuLight.Size, "light size");
        }

        static void Quality()
        {
            var q = new AgesManyLightQuality { samplesPerPixel = 1 };
            Expect(q.SampleLayout == new Vector2Int(1, 1), "1 sample layout");
            q.samplesPerPixel = 2;
            Expect(q.SampleLayout == new Vector2Int(2, 1), "2 sample layout");
            q.samplesPerPixel = 4;
            Expect(q.SampleLayout == new Vector2Int(2, 2), "4 sample layout");
            Expect(q.Downsample == new Vector2Int(2, 2), "default downsample");
        }

        static void FrameSource()
        {
            var cameraObject = new GameObject("manylight test camera");
            var lightObject = new GameObject("manylight test light");
            var source = new AgesManyLightManagedSource();
            try
            {
                var camera = cameraObject.AddComponent<Camera>();
                camera.transform.position = Vector3.zero;
                lightObject.transform.position = new Vector3(0f, 0f, 5f);
                lightObject.AddComponent<AgesManyLightSource>();

                Expect(source.TryBuildFrame(camera, 320, 180, out var first), "first frame");
                Expect(first.resetHistory, "first frame resets history");
                Expect(first.constants.counts.x >= 1, "light in view");
                var previous = new uint[1];
                first.prevIndex.GetData(previous, 0, 0, 1);
                Expect(previous[0] == 0xFFFFFFFFu, "new light has no previous index");

                Expect(source.TryBuildFrame(camera, 320, 180, out var second), "second frame");
                Expect(!second.resetHistory, "history kept");
                second.prevIndex.GetData(previous, 0, 0, 1);
                Expect(previous[0] == 0u, "previous index kept");
            }
            finally
            {
                source.Dispose();
                UnityEngine.Object.DestroyImmediate(cameraObject);
                UnityEngine.Object.DestroyImmediate(lightObject);
            }
        }
    }
}
