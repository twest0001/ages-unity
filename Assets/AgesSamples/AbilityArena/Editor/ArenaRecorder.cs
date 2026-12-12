// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Renders frames of the sample in batch Play mode; encode them with ffmpeg.
// AGES_RECORD=<folder> -batchmode -force-vulkan -executeMethod Ages.Samples.AbilityArena.EditorTools.ArenaRecorder.Run
using System;
using System.IO;
using Ages;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Samples.AbilityArena.EditorTools
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class ArenaRecorder
    {
        const string PendingKey = "Ages.Arena.Record";
        const int Fps = 30, Width = 1920, Height = 1080, WarmUp = 20;

        struct Take
        {
            public string Name;
            public int Frames;
            public Vector3 Position;
            public Vector3 Angles;
            public float Fov;
            public int Crowd, SwapAt;
        }

        static readonly Take[] s_Takes =
        {
            new Take { Name = "arena-fight-hot-swap", Frames = 24 * Fps, Position = new Vector3(0, 7.2f, -10.2f), Angles = new Vector3(32, 0, 0), Fov = 48, SwapAt = 12 * Fps },
            new Take { Name = "arena-fight-side", Frames = 12 * Fps, Position = new Vector3(-10, 4.5f, -5), Angles = new Vector3(18, 58, 0), Fov = 50 },
            new Take { Name = "crowd-10k", Frames = 12 * Fps, Position = new Vector3(0, 30, -16), Angles = new Vector3(46, 0, 0), Fov = 60, Crowd = 10000 },
        };

        /// <summary>Called with the exit code when the recording ends; replace it to carry on in the same editor.</summary>
        public static Action<int> Done = EditorApplication.Exit;

        static int s_Take, s_Frame = -1;
        static RenderTexture s_Target;
        static Texture2D s_Pixels;
        static ArenaFight s_Fight;
        static ArenaStatusBars s_Bars;
        static string s_Folder;

        public static void Run()
        {
            EditorSceneManager.OpenScene("Assets/AgesSamples/AbilityArena/AbilityArena.unity");
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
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

        static int s_LastPlayerFrame = -1;

        static void Step()
        {
            if (UnityEngine.Time.frameCount == s_LastPlayerFrame) return;
            s_LastPlayerFrame = UnityEngine.Time.frameCount;
            if (s_Frame < 0) Begin();
            var take = s_Takes[s_Take];
            int shot = s_Frame++ - WarmUp;
            if (shot < 0) return;
            if (take.SwapAt > 0 && shot == take.SwapAt)
            {
                var record = HotSwap.Swap("ability");
                bool ok = record != null && record.Succeeded;
                s_Bars.banner = ok ? $"native library hot swapped ({record.Milliseconds:F1} ms)" : "hot swap failed";
                Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} recording hot swap");
            }
            Capture(Path.Combine(s_Folder, take.Name, $"frame_{shot:00000}.png"));
            if (shot + 1 < take.Frames) return;
            Debug.Log($"recorded {take.Name}: {take.Frames} frames");
            if (++s_Take >= s_Takes.Length)
            {
                Finish(0);
                return;
            }
            Begin();
        }

        static void Begin()
        {
            var take = s_Takes[s_Take];
            s_Folder = Environment.GetEnvironmentVariable("AGES_RECORD") ?? "Temp/arena-frames";
            Directory.CreateDirectory(Path.Combine(s_Folder, take.Name));
            UnityEngine.Time.captureFramerate = Fps;
            s_Fight = Object.FindAnyObjectByType<ArenaFight>();
            // Every take is the same fight from its start.
            if (s_Take > 0) s_Fight.Restart();
            s_Frame = 0;
            if (s_Bars != null) Object.DestroyImmediate(s_Bars.gameObject);
            s_Bars = new GameObject("Status Bars").AddComponent<ArenaStatusBars>();
            s_Bars.fight = s_Fight;
            s_Bars.health = Colored(new Color(0.25f, 0.85f, 0.3f));
            s_Bars.mana = Colored(new Color(0.25f, 0.5f, 1f));
            s_Bars.shield = Colored(new Color(0.5f, 0.95f, 1f));
            if (take.Crowd > 0) s_Fight.BeginCrowd(take.Crowd);

            var camera = Camera.main;
            camera.transform.SetPositionAndRotation(take.Position, Quaternion.Euler(take.Angles));
            camera.fieldOfView = take.Fov;
        }

        static Material Colored(Color color)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
            material.SetColor("_BaseColor", color);
            return material;
        }

        static void Capture(string path)
        {
            if (s_Target == null)
            {
                s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
                s_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            }
            var camera = Camera.main;
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            if (!RenderPipeline.SupportsRenderRequest(camera, request)) throw new InvalidOperationException("render requests are not supported");
            RenderPipeline.SubmitRenderRequest(camera, request);
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            s_Pixels.Apply();
            RenderTexture.active = previous;
            File.WriteAllBytes(path, s_Pixels.EncodeToPNG());
        }

        static void Finish(int code)
        {
            SessionState.EraseBool(PendingKey);
            EditorApplication.update -= Update;
            UnityEngine.Time.captureFramerate = 0;
            Done(code);
        }
    }
}
