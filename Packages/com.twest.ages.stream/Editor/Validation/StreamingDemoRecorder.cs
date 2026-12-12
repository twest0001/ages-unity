// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Stream.Editor.Validation
{
    /// <summary>
    /// Renders the demo flythrough to PNG frames for review videos (needs a graphics
    /// device, so no -nographics):
    /// -executeMethod Ages.Stream.Editor.Validation.StreamingDemoRecorder.Run -agesFrames &lt;folder&gt;
    /// Writes &lt;folder&gt;/overhead (a fixed camera; proxies tinted magenta, loading range drawn)
    /// and &lt;folder&gt;/chase (behind the streaming source, natural colours) at 30 fps.
    /// </summary>
    public static class StreamingDemoRecorder
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 24;
        const float Dt = 1f / 60f;

        public static void Run()
        {
            int exit = 1;
            try
            {
                string[] args = Environment.GetCommandLineArgs();
                int at = Array.IndexOf(args, "-agesFrames");
                if (at < 0 || at + 1 >= args.Length) throw new ArgumentException("pass -agesFrames <folder>");
                Record(args[at + 1]);
                exit = 0;
            }
            catch (Exception e) { Debug.LogException(e); }
            if (Application.isBatchMode) EditorApplication.Exit(exit);
        }

        /// <summary>
        /// The kit's window screenshots, with a split scene open so the debugger and
        /// splitter have a world to show:
        /// -executeMethod Ages.Stream.Editor.Validation.StreamingDemoRecorder.CaptureWindows -agesScene &lt;scene&gt;
        /// </summary>
        public static void CaptureWindows()
        {
            string[] args = Environment.GetCommandLineArgs();
            int at = Array.IndexOf(args, "-agesScene");
            if (at >= 0 && at + 1 < args.Length) EditorSceneManager.OpenScene(args[at + 1], OpenSceneMode.Single);
            EditorKit.AgesWindowCapture.CaptureDocs();
        }

        static void Record(string folder)
        {
            var type = TypeCache.GetTypesDerivedFrom<IStreamingDemo>().First(t => !t.IsAbstract);
            var demo = (IStreamingDemo)Activator.CreateInstance(type);
            var d = demo.Generate();
            var split = SceneSplitter.Split(d.source, d.settings);
            if (!split.success) throw new SplitException("the split failed");
            if (!ProxyBaker.Build(split.layout, d.settings).success) throw new SplitException("the proxy bake failed");

            var scene = EditorSceneManager.OpenScene(split.persistentScenePath, OpenSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.55f, 0.58f, 0.65f);
            var world = Object.FindFirstObjectByType<StreamingWorld>();
            var sources = Object.FindObjectsByType<StreamingSource>().OrderBy(s => s.name, StringComparer.Ordinal).ToList();
            foreach (var s in sources) FlightRun.Call(s, "OnEnable");
            var moving = sources.First(s => s.targetState == StreamTargetState.Activated).transform;
            var layout = world.layout;
            world.CustomLoader = new LatencyCellLoader(new SceneCellLoader(layout.cells));

            // The fixed camera frames the stretch of the path the video covers.
            demo.Move(scene, 0);
            var from = moving.position;
            demo.Move(scene, Seconds);
            var to = moving.position;
            demo.Move(scene, Seconds * 0.5f);
            var middle = moving.position;
            var focus = (from + to + middle * 2) * 0.25f;
            var overhead = MakeCamera("Recorder overhead", 45);
            overhead.transform.position = focus + new Vector3(0, 1400, -1050);
            overhead.transform.LookAt(focus + new Vector3(0, 0, -80));
            var chase = MakeCamera("Recorder chase", 60);

            var marker = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            Object.DestroyImmediate(marker.GetComponent<Collider>());
            marker.transform.localScale = Vector3.one * 24;
            var markerMaterial = new Material(Shader.Find("Universal Render Pipeline/Unlit")) { color = new Color(1f, 0.85f, 0.1f) };
            marker.GetComponent<Renderer>().sharedMaterial = markerMaterial;
            var ring = new GameObject("Recorder range").AddComponent<LineRenderer>();
            ring.useWorldSpace = false;
            ring.loop = true;
            ring.widthMultiplier = 5;
            ring.sharedMaterial = markerMaterial;
            float range = layout.grids[0].loadingRange;
            ring.positionCount = 128;
            for (int i = 0; i < 128; i++)
            {
                float a = i / 128f * 2 * Mathf.PI;
                ring.SetPosition(i, new Vector3(Mathf.Cos(a) * range, 3, Mathf.Sin(a) * range));
            }

            var tint = new MaterialPropertyBlock();
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { antiAliasing = 4 };
            var image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            string overheadDir = Path.Combine(folder, "overhead"), chaseDir = Path.Combine(folder, "chase");
            Directory.CreateDirectory(overheadDir);
            Directory.CreateDirectory(chaseDir);

            world.Create();
            try
            {
                // Settle at the start so the video opens on a loaded world.
                for (int i = 0; i < 600; i++) world.Tick(Dt);
                int tick = 0;
                // The first renders of a session come out unlit while shaders warm up.
                demo.Move(scene, 0);
                chase.transform.position = moving.position - moving.forward * 90 + Vector3.up * 55;
                chase.transform.LookAt(moving.position + moving.forward * 120);
                string warmup = Path.Combine(folder, "warmup.png");
                for (int i = 0; i < 8; i++) Shoot(chase, target, image, warmup);
                File.Delete(warmup);
                for (int frame = 0; frame < Seconds * Fps; frame++)
                {
                    for (int k = 0; k < 60 / Fps; k++)
                    {
                        demo.Move(scene, ++tick * Dt);
                        world.Tick(Dt);
                    }
                    var position = moving.position;
                    var forward = moving.forward;

                    chase.transform.position = position - forward * 90 + Vector3.up * 55;
                    chase.transform.LookAt(position + forward * 120);
                    marker.SetActive(false);
                    ring.gameObject.SetActive(false);
                    SetTint(tint, false);
                    Shoot(chase, target, image, Path.Combine(chaseDir, $"frame_{frame:00000}.png"));

                    marker.SetActive(true);
                    ring.gameObject.SetActive(true);
                    marker.transform.position = position + Vector3.up * 20;
                    ring.transform.position = new Vector3(position.x, 0, position.z);
                    SetTint(tint, true);
                    Shoot(overhead, target, image, Path.Combine(overheadDir, $"frame_{frame:00000}.png"));
                }
            }
            finally
            {
                world.Shutdown();
                foreach (var s in sources) FlightRun.Call(s, "OnDisable");
                target.Release();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(image);
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            }
            Debug.Log($"AGES-PASS stream.video {Seconds * Fps} frames per view in {folder}");
        }

        /// <summary>Multiplies each proxy material's colour, so its detail stays visible.</summary>
        static void SetTint(MaterialPropertyBlock block, bool on)
        {
            foreach (var proxy in Object.FindObjectsByType<StreamProxy>())
            {
                if (!proxy.TryGetComponent<Renderer>(out var r)) continue;
                var materials = r.sharedMaterials;
                for (int i = 0; i < materials.Length; i++)
                {
                    if (!on || materials[i] == null || !materials[i].HasProperty("_BaseColor"))
                    {
                        r.SetPropertyBlock(null, i);
                        continue;
                    }
                    block.SetColor("_BaseColor", materials[i].GetColor("_BaseColor") * new Color(1.5f, 0.6f, 1.3f));
                    r.SetPropertyBlock(block, i);
                }
            }
        }

        static Camera MakeCamera(string name, float fov)
        {
            var camera = new GameObject(name).AddComponent<Camera>();
            camera.enabled = false;
            camera.fieldOfView = fov;
            camera.nearClipPlane = 1;
            camera.farClipPlane = 6000;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.55f, 0.68f, 0.85f);
            return camera;
        }

        static void Shoot(Camera camera, RenderTexture target, Texture2D image, string path)
        {
            var request = new RenderPipeline.StandardRequest { destination = target };
            if (RenderPipeline.SupportsRenderRequest(camera, request)) RenderPipeline.SubmitRenderRequest(camera, request);
            else
            {
                camera.targetTexture = target;
                camera.Render();
                camera.targetTexture = null;
            }
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            File.WriteAllBytes(path, image.EncodeToPNG());
        }
    }
}
