// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Before/after inspector screenshots for the issue fix buttons.
//   Unity -batchmode -force-vulkan -projectPath . -executeMethod Ages.EditorKit.AgesWindowCapture.CaptureFixShots -agesShotDir <folder>
using System.Linq;
using Ages.Cameras;
using Ages.Crowd;
using Ages.EditorKit;
using Ages.Gi;
using Ages.Hair;
using Ages.Post.Rendering;
using Ages.Replay;
using UnityEditor;
using UnityEngine;

namespace Ages.Batch
{
    static class FixShots
    {
        static GameObject Scratch(string name) => new GameObject(name);

        static void DeleteAssets(params string[] folders)
        {
            foreach (var f in folders)
                if (AssetDatabase.IsValidFolder(f)) AssetDatabase.DeleteAsset(f);
        }

        [AgesFixShot]
        static AgesFixShot GiWorld()
        {
            var root = Scratch("fixshot-gi");
            for (int i = 0; i < 3; i++)
            {
                var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
                cube.transform.SetParent(root.transform);
                cube.transform.position = new Vector3(i * 2, 0, 0);
            }
            var world = root.AddComponent<AgesGIWorld>();
            world.AutomaticObjects = false;
            return new AgesFixShot
            {
                Name = "gi-world",
                Target = world,
                FixLabels = new[] { "Turn on automatic objects", "Create quality asset" },
                Cleanup = () => { Object.DestroyImmediate(root); DeleteAssets("Assets/AGES/GI"); },
            };
        }

        [AgesFixShot]
        static AgesFixShot CrowdSpawner()
        {
            var go = Scratch("fixshot-crowd");
            var spawner = go.AddComponent<CrowdSpawner>();
            return new AgesFixShot
            {
                Name = "crowd-spawner",
                Target = spawner,
                FixLabels = new[] { "Create agent type", "Create Crowd World" },
                Cleanup = () =>
                {
                    foreach (var w in Object.FindObjectsByType<CrowdWorld>(FindObjectsInactive.Include)) Object.DestroyImmediate(w.gameObject);
                    Object.DestroyImmediate(go);
                    DeleteAssets("Assets/AGES/Crowd");
                },
            };
        }

        [AgesFixShot]
        static AgesFixShot KillCam()
        {
            var go = Scratch("fixshot-killcam");
            var kill = go.AddComponent<KillCam>();
            return new AgesFixShot
            {
                Name = "replay-killcam",
                Target = kill,
                FixLabels = new[] { "Create Replay Recorder" },
                Cleanup = () =>
                {
                    foreach (var r in Object.FindObjectsByType<ReplayRecorder>(FindObjectsInactive.Include)) Object.DestroyImmediate(r.gameObject);
                    Object.DestroyImmediate(go);
                },
            };
        }

        [AgesFixShot]
        static AgesFixShot PostFeature()
        {
            var feature = ScriptableObject.CreateInstance<AgesPostRendererFeature>();
            return new AgesFixShot
            {
                Name = "post-renderer-feature",
                Target = feature,
                FixLabels = new[] { "Create quality asset" },
                Cleanup = () => { Object.DestroyImmediate(feature); DeleteAssets("Assets/AGES/Post"); },
            };
        }

        [AgesFixShot]
        static AgesFixShot CameraSubject()
        {
            var go = Scratch("fixshot-camera");
            var subject = go.AddComponent<AgesCameraSubject>();
            return new AgesFixShot
            {
                Name = "camera-subject",
                Target = subject,
                FixLabels = new[] { "Create Ages Camera Brain" },
                Cleanup = () =>
                {
                    foreach (var b in Object.FindObjectsByType<AgesCameraBrain>(FindObjectsInactive.Include)) Object.DestroyImmediate(b.gameObject);
                    Object.DestroyImmediate(go);
                },
            };
        }
    }
}
