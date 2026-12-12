// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Renders the playground to PNG frames, stepping the world by hand:
//   Unity -batchmode -projectPath . -executeMethod Ages.Samples.Movement.EditorTools.PlaygroundVideos.Render -videoDir <dir>
using System;
using System.IO;
using System.Linq;
using Ages.Move;
using Unity.Burst;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Samples.Movement.EditorTools
{
    public static class PlaygroundVideos
    {
        const int Width = 1920, Height = 1080, Fps = 30;
        const float TickSeconds = 0.02f;

        public static void Render()
        {
            try
            {
                var args = Environment.GetCommandLineArgs();
                int at = Array.IndexOf(args, "-videoDir");
                if (at < 0) throw new ArgumentException("-videoDir <dir> is required");
                int only = Array.IndexOf(args, "-shot");
                RenderTo(args[at + 1], only < 0 ? null : args[only + 1]);
                EditorApplication.Exit(0);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Debug.Log("AGES-FAIL move.videos " + e.Message);
                EditorApplication.Exit(1);
            }
        }

        /// <summary>Every shot (or only the named one) as a folder of frames under `dir`.</summary>
        public static void RenderTo(string dir, string only = null)
        {
            BurstCompiler.Options.EnableBurstCompileSynchronously = true;
            ShaderUtil.allowAsyncCompilation = false;

            void Shot(string name, float seconds, Vector3 eye, Vector3 target, float fov, params float[] ghostAt)
            {
                if (only == null || only == name) Record(Path.Combine(dir, name), seconds, eye, target, fov, ghostAt);
            }

            Shot("stairs-slopes", 16, new Vector3(-8, 12, -9), new Vector3(-6, 1, 6), 45);
            Shot("platforms", 16, new Vector3(1, 15, -31), new Vector3(-1, 0, -4), 42);
            Shot("tunnel-pads", 18, new Vector3(2, 11, -18), new Vector3(2.5f, 0, -4.5f), 40);
            Shot("hotswap-ghost", 11, new Vector3(19, 3.5f, -2.5f), new Vector3(19, 1.3f, 5.5f), 45, 0.5f, 5.8f);
            if (only == null || only == "net-mispredict") RecordNet(Path.Combine(dir, "net-mispredict"), 14);
            Debug.Log("AGES-PASS move.videos frames written");
        }

        static void RecordNet(string dir, float seconds)
        {
            Directory.CreateDirectory(dir);
            EditorSceneManager.OpenScene(PlaygroundBuilder.NetScenePath, OpenSceneMode.Single);
            var net = Object.FindAnyObjectByType<PlaygroundNet>();
            foreach (var peer in net.peers) peer.world.tickSeconds = TickSeconds;
            net.Open();
            var camera = Camera.main;
            camera.transform.position = new Vector3(0.9f, 6.5f, -9.5f);
            camera.transform.LookAt(new Vector3(0.9f, 0.5f, 1));
            camera.fieldOfView = 35;
            var texture = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            var image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            int frames = Mathf.RoundToInt(seconds * Fps), shoves = 0;
            double owed = 0;
            try
            {
                WarmUp(camera, texture, image, dir);
                for (int frame = 0; frame < frames; frame++)
                {
                    // Shove the server's copy every three seconds after the first four.
                    if (frame >= (4 + 3 * shoves) * Fps)
                    {
                        net.Mispredict();
                        shoves++;
                    }
                    for (owed += 1.0 / Fps; owed >= TickSeconds; owed -= TickSeconds) net.Step();
                    net.Present((float)(owed / TickSeconds), 1f / Fps);
                    Frame(camera, texture, image, Path.Combine(dir, $"frame_{frame:D5}.png"));
                }
                string result = $"{net.Corrections} corrections, {net.ResimulatedTicks} ticks resimulated, " +
                                $"largest correction step {net.LargestCorrectionStep * 100:F2} cm per frame";
                File.WriteAllText(Path.Combine(dir, "result.txt"), result);
                Debug.Log($"[move video] net-mispredict: {frames} frames, {shoves} shoves, {result}");
            }
            finally
            {
                net.Close();
                foreach (var peer in net.peers) peer.world.Release();
                Object.DestroyImmediate(texture);
                Object.DestroyImmediate(image);
            }
        }

        // The first renders of a freshly opened scene come out dark.
        static void WarmUp(Camera camera, RenderTexture texture, Texture2D image, string dir)
        {
            for (int i = 0; i < 3; i++) Frame(camera, texture, image, Path.Combine(dir, "frame_00000.png"));
        }

        static void Frame(Camera camera, RenderTexture texture, Texture2D image, string path)
        {
            var request = new RenderPipeline.StandardRequest { destination = texture };
            if (RenderPipeline.SupportsRenderRequest(camera, request)) RenderPipeline.SubmitRenderRequest(camera, request);
            else
            {
                camera.targetTexture = texture;
                camera.Render();
                camera.targetTexture = null;
            }
            var active = RenderTexture.active;
            RenderTexture.active = texture;
            image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = active;
            File.WriteAllBytes(path, image.EncodeToPNG());
        }

        static void Record(string dir, float seconds, Vector3 eye, Vector3 target, float fov, float[] ghostAt)
        {
            Directory.CreateDirectory(dir);
            EditorSceneManager.OpenScene(PlaygroundBuilder.ScenePath, OpenSceneMode.Single);
            var director = Object.FindAnyObjectByType<PlaygroundDirector>();
            var world = director.world;
            world.automatic = false;
            world.tickSeconds = TickSeconds;
            world.Create();
            var bodies = Object.FindObjectsByType<AgesMotionBody>();
            foreach (var body in bodies) AgesMotionBody.Register(body);
            foreach (var motor in Object.FindObjectsByType<AgesCharacterMotor>().OrderBy(m => m.name, StringComparer.Ordinal))
                world.Add(motor);
            director.Bind();
            director.ghost.swap = () =>
            {
                var record = HotSwap.Swap(MoveSystem.Name);
                Debug.Log($"AGES-{(record != null && record.Succeeded ? "PASS" : "FAIL")} move.videos.swap at tick {world.Tick}");
            };

            var camera = director.view;
            camera.transform.position = eye;
            camera.transform.LookAt(target);
            camera.fieldOfView = fov;
            var texture = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            var image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            int frames = Mathf.RoundToInt(seconds * Fps), nextGhost = 0;
            double owed = 0;
            try
            {
                WarmUp(camera, texture, image, dir);
                for (int frame = 0; frame < frames; frame++)
                {
                    if (nextGhost < ghostAt.Length && frame >= ghostAt[nextGhost] * Fps)
                    {
                        director.ghost.Begin();
                        nextGhost++;
                    }
                    for (owed += 1.0 / Fps; owed >= TickSeconds; owed -= TickSeconds) world.Step();
                    float alpha = (float)(owed / TickSeconds);
                    world.Present(alpha, 1f / Fps);
                    director.Present((world.Tick - 2 + alpha) * TickSeconds);

                    Frame(camera, texture, image, Path.Combine(dir, $"frame_{frame:D5}.png"));
                }
                if (ghostAt.Length > 0)
                {
                    File.WriteAllText(Path.Combine(dir, "result.txt"), director.ghost.Result);
                    Debug.Log($"AGES-{(director.ghost.Identical ? "PASS" : "FAIL")} move.videos.ghost {director.ghost.Result}");
                }
                Debug.Log($"[move video] {Path.GetFileName(dir)}: {frames} frames, host batches mean {world.AverageBatches:F2} " +
                          $"max {world.MaxBatches}, over budget {world.BudgetExceededTotal}");
            }
            finally
            {
                director.Unbind();
                world.Release();
                foreach (var body in bodies) AgesMotionBody.Unregister(body);
                Object.DestroyImmediate(texture);
                Object.DestroyImmediate(image);
            }
        }
    }
}
