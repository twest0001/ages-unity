// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One batch run: the rigvm validator, then the demo in Play mode with its behaviour checks, writing every
// frame as PNG (encode with ffmpeg), then the editor window captures.
// AGES_RECORD=<folder> -batchmode -force-vulkan -executeMethod Ages.Samples.Rigvm.RigVmRecorder.Run
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Rigvm;
using Ages.Rigvm.EditorTools.Tests;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Samples.Rigvm
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class RigVmRecorder
    {
        const string PendingKey = "Ages.Rigvm.Record";
        const string Root = "Assets/AgesSamples/Rigvm";
        const int Fps = 30, Width = 1920, Height = 1080;

        static RenderTexture s_Target;
        static Texture2D s_Pixels;
        static int s_Frame = -4, s_LastPlayerFrame = -1;
        static RenderPipelineAsset s_Pipeline;

        static string Folder => Environment.GetEnvironmentVariable("AGES_RECORD") ?? "native/build/video_frames/rigvm";

        public static void Run()
        {
            try
            {
                if (!RigVmValidator.Validate()) Debug.LogError("AGES-FAIL rigvm validator, see Logs/");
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

        static Material Persist(string name, Color colour)
        {
            var path = $"{Root}/{name}.mat";
            var material = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (material != null) return material;
            material = new Material(GraphicsSettings.currentRenderPipeline.defaultShader) { color = colour };
            material.SetColor("_BaseColor", colour);
            AssetDatabase.CreateAsset(material, path);
            return material;
        }

        enum Solver { Fabrik, TwoBone, Ccdik }

        static GameObject Prim(PrimitiveType type, string name, Transform parent, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go;
        }

        // A chain of `count` bones along local +x, `length` apart, with a position control "target".
        static RigVmDemo.Rig BuildRig(string label, Solver solver, int count, float length, float x, Color colour,
            Vector3 centre, Vector3 amplitude, Vector3 speed, float phase, float tolerance)
        {
            var hierarchy = ScriptableObject.CreateInstance<RigHierarchyAsset>();
            for (int i = 0; i < count; i++)
                hierarchy.elements.Add(new RigElement
                {
                    name = "b" + i, kind = RigElementKind.Bone, parent = i - 1,
                    position = i == 0 ? Vector3.zero : new Vector3(length, 0, 0),
                    rotation = Quaternion.identity, scale = Vector3.one,
                });
            hierarchy.elements.Add(new RigElement
            {
                name = "target", kind = RigElementKind.Control, controlType = RigControlType.Position, parent = -1,
                rotation = Quaternion.identity, scale = Vector3.one,
            });
            hierarchy.Cook();
            AssetDatabase.CreateAsset(hierarchy, $"{Root}/{label} hierarchy.asset");

            var g = new RigGraphBuilder();
            int solve = g.Add("event.solve");
            int Item(string name, RigElementKind kind)
            {
                int n = g.Add("rig.item");
                g.Set(n, "kind", (int)kind);
                g.SetName(n, "name", name);
                return n;
            }
            int target = Item("target", RigElementKind.Control);
            int effector = g.Add("rig.get_transform");
            g.Set(effector, "space", 1);
            g.Link(target, "item", effector, "item");
            int ik;
            switch (solver)
            {
                case Solver.TwoBone:
                    ik = g.Add("rig.two_bone_ik");
                    g.Link(Item("b0", RigElementKind.Bone), "item", ik, "item_a");
                    g.Link(Item("b1", RigElementKind.Bone), "item", ik, "item_b");
                    g.Link(Item("b2", RigElementKind.Bone), "item", ik, "effector_item");
                    g.Set(ik, "pole_vector", new Vector3(0, 0, -1));
                    break;
                default:
                    ik = g.Add(solver == Solver.Fabrik ? "rig.fabrik" : "rig.ccdik");
                    g.Link(Item("b0", RigElementKind.Bone), "item", ik, "root_item");
                    g.Link(Item("b" + (count - 1), RigElementKind.Bone), "item", ik, "tip_item");
                    break;
            }
            g.Link(solve, "then", ik, "exec");
            g.Link(effector, "transform", ik, "effector");
            var messages = new List<string>();
            var program = g.Compile(messages);
            foreach (var m in messages) Debug.Log($"  rigvm compile [{label}]: {m}");
            if (program == null) throw new InvalidOperationException($"{label}: the rig program did not compile");
            var asset = ScriptableObject.CreateInstance<RigGraphAsset>();
            asset.hierarchy = hierarchy;
            asset.SetProgram(program);
            AssetDatabase.CreateAsset(asset, $"{Root}/{label} program.asset");

            var body = Persist(label + " body", colour);
            var joint = Persist(label + " joint", Color.Lerp(colour, Color.white, 0.55f));
            var root = new GameObject(label);
            root.transform.position = new Vector3(x, 0.4f, 0);
            root.transform.rotation = Quaternion.Euler(0, 0, 90); // chain points up
            var bones = new Transform[count];
            for (int i = 0; i < count; i++)
            {
                var b = new GameObject("b" + i).transform;
                b.SetParent(i == 0 ? root.transform : bones[i - 1], false);
                b.localPosition = i == 0 ? Vector3.zero : new Vector3(length, 0, 0);
                bones[i] = b;
                bool tip = i == count - 1;
                var ball = Prim(PrimitiveType.Sphere, "joint", b, joint);
                ball.transform.localScale = Vector3.one * (tip ? 0.34f : 0.24f);
                if (tip) continue;
                var link = Prim(PrimitiveType.Capsule, "link", b, body);
                link.transform.localPosition = new Vector3(length * 0.5f, 0, 0);
                link.transform.localRotation = Quaternion.Euler(0, 0, 90);
                link.transform.localScale = new Vector3(0.16f, length * 0.5f - 0.02f, 0.16f);
            }

            var pedestal = Prim(PrimitiveType.Cylinder, label + " pedestal", null, Persist("Pedestal", new Color(0.35f, 0.37f, 0.42f)));
            pedestal.transform.position = new Vector3(x, 0.2f, 0);
            pedestal.transform.localScale = new Vector3(0.8f, 0.2f, 0.8f);

            var marker = Prim(PrimitiveType.Sphere, label + " target", null, Persist(label + " target", colour * 0.5f + Color.white * 0.5f));
            marker.transform.localScale = Vector3.one * 0.26f;

            var graph = root.AddComponent<RigGraph>();
            graph.graph = asset;
            return new RigVmDemo.Rig
            {
                label = label, graph = graph, target = marker.transform, tip = bones[count - 1], bones = bones,
                centre = centre, amplitude = amplitude, speed = speed, phase = phase, tolerance = tolerance,
            };
        }

        static void BuildScene()
        {
            AssetDatabase.DeleteAsset(Root + "/rigs");
            foreach (var old in AssetDatabase.FindAssets("t:ScriptableObject", new[] { Root }))
                AssetDatabase.DeleteAsset(AssetDatabase.GUIDToAssetPath(old));
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.5f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(50f, -35f, 0f);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.40f, 0.43f, 0.50f);

            var view = new GameObject("Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            view.fieldOfView = 36f;
            view.clearFlags = CameraClearFlags.SolidColor;
            view.backgroundColor = new Color(0.55f, 0.65f, 0.78f);
            view.transform.position = new Vector3(0, 2.3f, -11.5f);
            view.transform.LookAt(new Vector3(0, 2.0f, 0));
            var data = view.GetUniversalAdditionalCameraData();
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;

            var ground = Prim(PrimitiveType.Cube, "Ground", null, Persist("Ground", new Color(0.72f, 0.74f, 0.76f)));
            ground.transform.position = new Vector3(0, -0.5f, 0);
            ground.transform.localScale = new Vector3(60, 1, 40);
            var wall = Prim(PrimitiveType.Cube, "Wall", null, Persist("Wall", new Color(0.82f, 0.84f, 0.88f)));
            wall.transform.position = new Vector3(0, 5, 4.5f);
            wall.transform.localScale = new Vector3(60, 12, 0.3f);

            var demo = new GameObject("Demo").AddComponent<RigVmDemo>();
            demo.view = view;
            demo.rigs = new[]
            {
                BuildRig("Tentacle (FABRIK)", Solver.Fabrik, 8, 0.5f, -3.4f, new Color(0.95f, 0.50f, 0.15f),
                    new Vector3(2.2f, 0, 0), new Vector3(0.6f, 1.2f, 1.2f), new Vector3(0.9f, 1.3f, 1.1f), 0.0f, 0.04f),
                BuildRig("Arm (two-bone IK)", Solver.TwoBone, 3, 1.2f, 0f, new Color(0.15f, 0.70f, 0.70f),
                    new Vector3(1.4f, 0, 0), new Vector3(0.4f, 0.8f, 0.8f), new Vector3(1.1f, 0.8f, 1.4f), 2.0f, 0.04f),
                BuildRig("Chain (CCDIK)", Solver.Ccdik, 7, 0.5f, 3.4f, new Color(0.65f, 0.40f, 0.90f),
                    new Vector3(1.8f, 0, 0), new Vector3(0.5f, 1.0f, 1.0f), new Vector3(0.7f, 1.2f, 0.9f), 4.0f, 0.12f),
            };
            AssetDatabase.SaveAssets();
            EditorSceneManager.SaveScene(scene, Root + "/RigVmDemo.unity");
        }

        // 4096 shadow map, 4 cascades fitted to the scene, high soft shadows, on a copy of the project's pipeline asset.
        static void Quality()
        {
            var current = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (current == null) throw new InvalidOperationException("URP is not the render pipeline");
            var copy = Object.Instantiate(current);
            copy.mainLightShadowmapResolution = 4096;
            copy.shadowCascadeCount = 4;
            copy.shadowDistance = 24f;
            copy.msaaSampleCount = 1;
            copy.renderScale = 1f;
            var so = new SerializedObject(copy);
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = 3;
            so.ApplyModifiedPropertiesWithoutUndo();
            s_Pipeline = QualitySettings.renderPipeline;
            QualitySettings.renderPipeline = copy;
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
                Finish(false);
            }
        }

        static void Step()
        {
            if (Time.frameCount == s_LastPlayerFrame) return;
            s_LastPlayerFrame = Time.frameCount;
            var demo = Object.FindAnyObjectByType<RigVmDemo>();
            if (s_Frame < -3)
            {
                Quality();
                Time.captureFramerate = Fps;
                Directory.CreateDirectory(Folder);
                s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
                s_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
                s_Frame++;
                return;
            }
            Render(demo.view);
            if (s_Frame < 0)
            {
                s_Frame++; // the first renders come out dark: throw a few away
                return;
            }
            demo.Measure();
            File.WriteAllBytes(Path.Combine(Folder, $"frame_{s_Frame:00000}.png"), s_Pixels.EncodeToPNG());
            float seconds = float.TryParse(Environment.GetEnvironmentVariable("AGES_RECORD_SECONDS"), out var s) ? s : RigVmDemo.Seconds;
            if (++s_Frame < Mathf.RoundToInt(seconds * Fps)) return;
            demo.Judge();
            foreach (var (ok, what) in demo.results) Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} rigvm play: {what}");
            Finish(demo.results.All(r => r.ok));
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

        // Then the editor windows are captured in the same run; that call exits the editor.
        static void Finish(bool ok)
        {
            SessionState.EraseBool(PendingKey);
            EditorApplication.update -= Update;
            Time.captureFramerate = 0;
            if (s_Pipeline != null) QualitySettings.renderPipeline = s_Pipeline;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} rigvm play: demo run");
            Ages.EditorKit.AgesWindowCapture.CaptureDocs();
        }
    }
}
