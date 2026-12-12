// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Renders the sample scenes to PNG frames for review videos (batch mode, no -quit):
//   -executeMethod Ages.Samples.Animation.AnimVideos.Run
// then ffmpeg encodes native/build/video_frames/<name>/frame_%05d.png.
using System;
using System.IO;
using System.Linq;
using Ages.Anim;
using Unity.Burst;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Samples.Animation
{
    public static class AnimVideos
    {
        const int Width = 1920, Height = 1080, Fps = 30;

        public static void Run()
        {
            int failed = RecordAll();
            if (Application.isBatchMode) EditorApplication.Exit(failed == 0 ? 0 : 1);
        }

        /// <summary>Builds the sample scenes and renders them; returns how many failed.</summary>
        public static int RecordAll()
        {
            int failed = 0;
            BurstCompiler.Options.EnableBurstCompileSynchronously = true;
            ShaderUtil.allowAsyncCompilation = false;
            string only = Environment.GetEnvironmentVariable("AGES_VIDEO_SCENES");
            try { SampleBuilder.Build(); }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL animation sample build | " + e);
                return 1;
            }
            foreach (var name in SampleBuilder.SceneNames)
            {
                if (!string.IsNullOrEmpty(only) && !only.Split(',').Contains(name)) continue;
                try { Record(name); }
                catch (Exception e)
                {
                    failed++;
                    Debug.LogError($"AGES-FAIL video {name} | {e}");
                }
            }
            return failed;
        }

        static void Record(string name)
        {
            EditorSceneManager.OpenScene(SampleBuilder.Scenes + "/" + name + ".unity");
            var director = Object.FindAnyObjectByType<SampleDirector>();
            var world = new GameObject("video world").AddComponent<AgesAnimationWorld>();
            world.automatic = false;
            var folder = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "native/build/video_frames", name);
            if (Directory.Exists(folder)) Directory.Delete(folder, true);
            Directory.CreateDirectory(folder);

            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
            var pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            try
            {
                director.Begin(world);
                foreach (var skinned in Object.FindObjectsByType<SkinnedMeshRenderer>())
                    skinned.forceMatrixRecalculationPerRender = true;
                // The first render comes out dark while shaders and shadows are set up: throw one away.
                var warmUp = new RenderPipeline.StandardRequest { destination = target };
                if (RenderPipeline.SupportsRenderRequest(director.view, warmUp))
                    RenderPipeline.SubmitRenderRequest(director.view, warmUp);
                int frames = Mathf.RoundToInt(director.seconds * Fps);
                float dt = 1f / Fps;
                for (int f = 0; f < frames; f++)
                {
                    float time = f * dt;
                    director.Tick(time, dt);
                    world.Step(dt);
                    director.AfterStep(time, dt);

                    var request = new RenderPipeline.StandardRequest { destination = target };
                    if (RenderPipeline.SupportsRenderRequest(director.view, request))
                        RenderPipeline.SubmitRenderRequest(director.view, request);
                    else
                    {
                        director.view.targetTexture = target;
                        director.view.Render();
                        director.view.targetTexture = null;
                    }
                    RenderTexture.active = target;
                    pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                    RenderTexture.active = null;
                    File.WriteAllBytes(Path.Combine(folder, $"frame_{f:D5}.png"), pixels.EncodeToPNG());
                }
                Debug.Log($"AGES-PASS video {name} | {frames} frames at {Fps} fps in {folder}");
            }
            finally
            {
                world.Release();
                Object.DestroyImmediate(world.gameObject);
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(pixels);
            }
        }
    }
}
