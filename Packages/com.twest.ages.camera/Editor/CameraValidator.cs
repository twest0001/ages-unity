// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch: -executeMethod Ages.Cameras.Editor.CameraValidator.RunBatch
using System;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Cameras.Editor
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class CameraValidator
    {
        static int s_Failures;

        [MenuItem("Tools/AGES/Camera/Validate All")]
        public static void ValidateAll()
        {
            s_Failures = 0;
            Item("binding sizes", () =>
            {
                foreach (var (name, type, size) in AgesCameraH.Structs)
                    if (UnsafeUtility.SizeOf(type) != size) throw new Exception($"{name} is {UnsafeUtility.SizeOf(type)} bytes, native {size}");
            });
            Item("library", () =>
            {
                var handle = CameraSystem.Handle;
                handle.Open();
                if (handle.Desc->api_major != AgesCameraH.AGES_CAMERA_API_MAJOR) throw new Exception("wrong API version");
            });
            foreach (var guid in AssetDatabase.FindAssets("t:" + nameof(AgesCameraSet)))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                Item("set " + path, () =>
                {
                    var set = AssetDatabase.LoadAssetAtPath<AgesCameraSet>(path);
                    var problems = CameraSetChecks.Check(set);
                    if (problems.Count > 0) throw new Exception(string.Join(" ", problems));
                });
            }
            Item("open scenes", CheckScenes);
        }

        public static void RunBatch()
        {
            ValidateAll();
            EditorApplication.Exit(s_Failures == 0 ? 0 : 1);
        }

        static void CheckScenes()
        {
            foreach (var brain in UnityEngine.Object.FindObjectsByType<AgesCameraBrain>(FindObjectsInactive.Include))
                foreach (var component in brain.GetComponents<Component>())
                    if (component && component.GetType().Name == "CinemachineBrain")
                        throw new Exception($"{brain.name} also has a CinemachineBrain: only one may drive the camera.");
            foreach (var subject in UnityEngine.Object.FindObjectsByType<AgesCameraSubject>(FindObjectsInactive.Include))
            {
                if (!subject.brain || !subject.set) throw new Exception($"{subject.name} needs a brain and a camera set.");
                if (subject.targets.Count > AgesCameraH.AGES_CAMERA_MAX_TARGETS) throw new Exception($"{subject.name} has too many targets.");
            }
        }

        static void Item(string name, Action check)
        {
            try
            {
                check();
                Debug.Log($"AGES-PASS camera {name}");
            }
            catch (Exception e)
            {
                s_Failures++;
                Debug.Log($"AGES-FAIL camera {name}: {e.Message}");
            }
        }
    }
}
