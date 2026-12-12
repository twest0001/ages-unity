// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One batch run: the physanim validator, then the demo in Play mode with its
// behaviour checks, writing every frame as PNG (encode with ffmpeg).
// AGES_RECORD=<folder> -batchmode -force-vulkan -executeMethod Ages.Samples.PhysAnim.PhysAnimRecorder.Run
using System;
using System.IO;
using System.Linq;
using Ages.Anim;
using Ages.Physics;
using Ages.PhysAnim;
using Ages.PhysAnim.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Samples.PhysAnim
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class PhysAnimRecorder
    {
        const string PendingKey = "Ages.PhysAnim.Record";
        const string Root = "Assets/AgesSamples/PhysAnim", Anim = "Assets/AgesSamples/Animation/Content/";
        const int Fps = 30, Width = 1920, Height = 1080;

        static RenderTexture s_Target;
        static Texture2D s_Pixels;
        static int s_Frame = -3, s_LastPlayerFrame = -1;

        static string Folder => Environment.GetEnvironmentVariable("AGES_RECORD") ?? "native/build/video_frames/physanim";

        public static void Run()
        {
            try
            {
                if (!PhysAnimValidator.Validate()) Debug.LogError("AGES-FAIL physanim validator, see Logs/");
                BuildScene();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorApplication.Exit(1);
                return;
            }
            SessionState.SetBool(PendingKey, true);
            Hook();
            EditorApplication.EnterPlaymode();
        }

        static T Load<T>(string path) where T : Object =>
            AssetDatabase.LoadAssetAtPath<T>(path) ?? throw new FileNotFoundException(path);

        static Material Persist(string name, Color colour)
        {
            var path = $"{Root}/{name}.mat";
            var material = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (material != null) return material;
            material = new Material(GraphicsSettings.currentRenderPipeline.defaultShader) { color = colour };
            AssetDatabase.CreateAsset(material, path);
            return material;
        }

        static void BuildScene()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.2f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(48f, -55f, 0f);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.42f, 0.45f, 0.5f);

            var view = new GameObject("Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            view.fieldOfView = 36f;
            view.clearFlags = CameraClearFlags.SolidColor;
            view.backgroundColor = new Color(0.55f, 0.65f, 0.78f);

            var ground = GameObject.CreatePrimitive(PrimitiveType.Cube);
            ground.name = "Ground";
            Object.DestroyImmediate(ground.GetComponent<Collider>());
            ground.transform.position = new Vector3(0, -0.5f, 0);
            ground.transform.localScale = new Vector3(60, 1, 60);
            ground.GetComponent<Renderer>().sharedMaterial = Load<Material>(Anim + "Ground.mat");
            ground.AddComponent<AgesBoxCollider>().size = Vector3.one;
            // Stripes one metre apart, so walking reads against a plain floor.
            var stripe = Persist("Stripe", new Color(0.25f, 0.27f, 0.3f));
            for (int i = -30; i <= 30; i++)
            {
                var line = GameObject.CreatePrimitive(PrimitiveType.Cube);
                Object.DestroyImmediate(line.GetComponent<Collider>());
                line.transform.position = new Vector3(0, 0.001f, i);
                line.transform.localScale = new Vector3(60, 0.002f, 0.03f);
                line.GetComponent<Renderer>().sharedMaterial = stripe;
            }
            new GameObject("AGES Physics World").AddComponent<AgesPhysicsWorld>();

            var prefab = Load<GameObject>(Anim + "RigA.prefab");
            var character = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            var twin = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            twin.name = "Twin (animation only)";
            foreach (var r in twin.GetComponentsInChildren<Renderer>()) r.enabled = false;

            var asset = Ragdoll(character.transform);
            var ragdoll = character.AddComponent<AgesRagdoll>();
            ragdoll.asset = asset;

            var demo = new GameObject("Demo").AddComponent<PhysAnimDemo>();
            demo.ragdoll = ragdoll;
            demo.twin = twin.transform;
            demo.idle = Load<AnimationClip>(Anim + "Idle in place.anim");
            demo.walk = Load<AnimationClip>(Anim + "Walk in place.anim");
            demo.view = view;
            demo.ballMaterial = Persist("Ball", new Color(0.9f, 0.15f, 0.1f));
            EditorSceneManager.SaveScene(scene, Root + "/PhysAnimDemo.unity");
        }

        // The setup wizard's ragdoll, with the hips and legs kinematic: only the upper body is physical until a drop.
        static AgesRagdollAsset Ragdoll(Transform character)
        {
            var bones = character.GetComponentsInChildren<Transform>().ToDictionary(t => t.name);
            var path = Root + "/RigA ragdoll.asset";
            AssetDatabase.DeleteAsset(path);
            var asset = ScriptableObject.CreateInstance<AgesRagdollAsset>();
            asset.skeleton = Load<AgesSkeleton>(Anim + "RigA skeleton.asset");
            RagdollSetup.Build(asset, character, role =>
            {
                string name = role switch
                {
                    HumanBodyBones.Hips => "hips", HumanBodyBones.Spine => "spine", HumanBodyBones.Chest => "chest",
                    HumanBodyBones.Head => "head",
                    HumanBodyBones.LeftUpperArm => "l_upperarm", HumanBodyBones.LeftLowerArm => "l_lowerarm",
                    HumanBodyBones.LeftHand => "l_hand", HumanBodyBones.RightUpperArm => "r_upperarm",
                    HumanBodyBones.RightLowerArm => "r_lowerarm", HumanBodyBones.RightHand => "r_hand",
                    HumanBodyBones.LeftUpperLeg => "l_upperleg", HumanBodyBones.LeftLowerLeg => "l_lowerleg",
                    HumanBodyBones.LeftFoot => "l_foot", HumanBodyBones.RightUpperLeg => "r_upperleg",
                    HumanBodyBones.RightLowerLeg => "r_lowerleg", HumanBodyBones.RightFoot => "r_foot",
                    _ => null,
                };
                return name == null ? null : bones[name];
            });
            foreach (var body in asset.bodies)
                if (body.bone.EndsWith("leg")) body.kinematic = true;
            // Hanging arms rest against the trunk and thighs; do not let them fight.
            foreach (var arm in new[] { "l_upperarm", "l_lowerarm", "r_upperarm", "r_lowerarm" })
                foreach (var other in new[] { "hips", "spine", "chest", "l_upperleg", "r_upperleg" })
                    asset.disabledPairs.Add(new RagdollBonePair { a = other, b = arm });
            AssetDatabase.CreateAsset(asset, path);
            RagdollIssues.Cook(asset);
            if (!asset.IsCooked) throw new InvalidOperationException("cook: " + asset.CookError);
            AssetDatabase.SaveAssets();
            return asset;
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(PendingKey, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            try { Step(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                Finish(1);
            }
        }

        static void Step()
        {
            if (Time.frameCount == s_LastPlayerFrame) return;
            s_LastPlayerFrame = Time.frameCount;
            var demo = Object.FindAnyObjectByType<PhysAnimDemo>();
            if (s_Frame < 0)
            {
                // The first render comes out dark: throw a few away.
                Time.captureFramerate = Fps;
                Directory.CreateDirectory(Folder);
                s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
                s_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
                Render(demo.view);
                s_Frame++;
                return;
            }
            demo.Measure();
            Render(demo.view);
            File.WriteAllBytes(Path.Combine(Folder, $"frame_{s_Frame:00000}.png"), s_Pixels.EncodeToPNG());
            float seconds = float.TryParse(Environment.GetEnvironmentVariable("AGES_RECORD_SECONDS"), out var s) ? s : PhysAnimDemo.Seconds;
            if (++s_Frame < Mathf.RoundToInt(seconds * Fps)) return;
            demo.Judge();
            File.WriteAllText("Logs/ages-physanim-trace.csv", demo.trace.ToString());
            foreach (var (ok, what) in demo.results) Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} physanim play: {what}");
            Finish(demo.results.All(r => r.ok) ? 0 : 1);
        }

        static void Render(Camera camera)
        {
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            RenderPipeline.SubmitRenderRequest(camera, request);
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            s_Pixels.Apply();
            RenderTexture.active = previous;
        }

        static void Finish(int code)
        {
            SessionState.EraseBool(PendingKey);
            EditorApplication.update -= Update;
            Time.captureFramerate = 0;
            EditorApplication.Exit(code);
        }
    }
}
