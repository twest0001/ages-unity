// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Ages.Sky.Components;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Editor
{
    // The generated structs of the same names live in Ages.Sky: these are the components.
    using AgesSkyLight = Ages.Sky.Components.AgesSkyLight;

    /// <summary>
    /// Frame sequences of the demo scene as PNGs under native/out/video/&lt;name&gt;/,
    /// to be encoded outside Unity.
    ///
    /// The frames are recorded in Play mode, one per player-loop frame, in order,
    /// with time stepped by Time.captureFramerate: URP's temporal anti-aliasing and
    /// the sky's own histories (cloud reconstruction, volumetric fog) run exactly as
    /// in a game. Render requests would not do (URP treats each one as a redraw of
    /// the same frame and keeps no TAA history for it).
    /// -executeMethod Ages.Sky.Editor.SkyVideos.Render (ends the editor when done)
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class SkyVideos
    {
        const int Width = 1920, Height = 1080, Fps = 30;
        // Frames rendered before the first one written, so that histories and the
        // ambient light have settled.
        const int SettleFrames = 30;
        const string PendingKey = "Ages.Sky.Videos.Pending";

        sealed class Sequence
        {
            public string name;
            public float seconds;
            public Action<SkyDemoScene> setup;
            public Action<SkyDemoScene, float> animate;
        }

        static List<Sequence> s_Sequences;
        static SkyRenderRig s_Rig;
        static Action s_Then;
        static int s_Index, s_Frame, s_LastPlayerFrame;
        static bool s_Failed, s_Exiting;
        static SkyDemoScene s_Demo;
        static VolumeProfile s_Profile;
        static RenderTexture s_Target;
        static Texture2D s_Image;
        static string s_Folder;

        public static string OutputRoot => Path.Combine(SystemPaths.ProjectRoot, "native", "out", "video");

        // Development tool, not a menu item: it enters Play mode and writes frames into the project.
        public static void Render() => RecordThen(null);

        /// <summary>
        /// Records every sequence in Play mode, leaves Play mode, then calls
        /// <paramref name="then"/> (or, when null in batch mode, ends the editor).
        /// Logs AGES-PASS/FAIL sky.videos.
        /// </summary>
        public static void RecordThen(Action then)
        {
            s_Then = then;
            s_Failed = false;
            s_Exiting = false;
            s_Index = -1;
            s_Sequences = Sequences();
            s_Rig = new SkyRenderRig();
            // TAA needs a single-sample target.
            s_Rig.Asset.msaaSampleCount = 1;
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        // A domain reload would have lost the recorder's state: report it rather than hang.
        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(PendingKey, false) || s_Sequences != null) return;
            SessionState.EraseBool(PendingKey);
            Debug.LogError("AGES-FAIL sky.videos: the recorder's state was lost by a domain reload");
            if (Application.isBatchMode) EditorApplication.Exit(1);
        }

        static List<Sequence> Sequences() => new List<Sequence>
        {
            new Sequence
            {
                name = "sky-day-cycle", seconds = 20f,
                setup = demo => Look(demo, new Vector3(0f, 40f, -30f), 100f, -8f, 70f),
                // 05:30 to 19:30 on an equinox day, seen toward the east of south.
                animate = (demo, t) => demo.sun.transform.rotation = SunPath.LightRotation(Mathf.Lerp(5.6f, 18.4f, t), 45f),
            },
            new Sequence
            {
                name = "sky-low-sun-fog", seconds = 14f,
                setup = demo =>
                {
                    Look(demo, new Vector3(0f, 9f, 10f), 12f, -2f, 60f);
                    demo.fog.settings.flags |= HeightFogFlags.VolumetricFog;
                    demo.fog.settings.densityPerM = 0.006f;
                    demo.fog.settings.volumetricDistanceM = 200f;
                    demo.fog.MarkInitialised();
                },
                animate = (demo, t) => demo.SetSun(Mathf.Lerp(-3f, 14f, t), -25f),
            },
            new Sequence
            {
                name = "sky-four-looks", seconds = 16f,
                setup = demo => Look(demo, new Vector3(0f, 60f, -40f), 5f, -3f, 65f),
                animate = (demo, t) =>
                {
                    demo.SetSun(18f, 35f);
                    var kind = (SkyPresetKind)Mathf.Min((int)(t * 4f), 3);
                    if (demo.root.name != kind.ToString())
                    {
                        demo.root.name = kind.ToString();
                        var clouds = demo.environment.GetComponent<AgesVolumetricClouds>();
                        SkyPresets.Fill(kind, demo.atmosphere.settings, demo.fog.settings, clouds.settings);
                        clouds.MarkInitialised();
                        demo.atmosphere.MarkInitialised();
                        demo.fog.MarkInitialised();
                    }
                },
            },
        };

        static void Look(SkyDemoScene demo, Vector3 position, float yaw, float pitch, float fov)
        {
            demo.camera.transform.position = position;
            demo.camera.transform.rotation = Quaternion.Euler(pitch, yaw, 0f);
            demo.camera.fieldOfView = fov;
        }

        static void Update()
        {
            if (s_Exiting)
            {
                if (EditorApplication.isPlaying) return;
                Finish();
                return;
            }
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            // One rendered frame per player-loop frame, so TAA sees a new frame each time.
            if (Time.frameCount == s_LastPlayerFrame) return;
            s_LastPlayerFrame = Time.frameCount;
            try
            {
                if (s_Demo == null && !Begin()) return;
                Step();
            }
            catch (Exception e)
            {
                s_Failed = true;
                Debug.LogError($"AGES-FAIL sky.videos {Current?.name}: {e}");
                EndSequence();
                Leave();
            }
        }

        static Sequence Current => s_Sequences != null && s_Index >= 0 && s_Index < s_Sequences.Count ? s_Sequences[s_Index] : null;

        // The next sequence's scene, or false (and leave Play mode) after the last.
        static bool Begin()
        {
            s_Index++;
            if (Current == null)
            {
                Leave();
                return false;
            }
            if (GraphicsSettings.currentRenderPipeline != s_Rig.Asset)
                throw new InvalidOperationException("Play mode is not rendering with the rig's URP asset");
            Time.captureFramerate = Fps;
            s_Demo = s_Rig.BuildDemo();
            s_Demo.AddClouds();
            Current.setup(s_Demo);

            // The usual URP look: filmic tonemapping, so the sun and horizon do not clip.
            s_Profile = ScriptableObject.CreateInstance<VolumeProfile>();
            s_Profile.Add<Tonemapping>(true).mode.Override(TonemappingMode.Neutral);
            s_Demo.root.AddComponent<Volume>().sharedProfile = s_Profile;

            var cameraData = s_Demo.camera.GetUniversalAdditionalCameraData();
            cameraData.renderPostProcessing = true;
            cameraData.antialiasing = AntialiasingMode.TemporalAntiAliasing;
            cameraData.taaSettings.quality = TemporalAAQuality.High;
            s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB)
            {
                name = "AGES sky video",
                hideFlags = HideFlags.HideAndDontSave,
            };
            s_Target.Create();
            s_Demo.camera.targetTexture = s_Target;
            s_Demo.camera.enabled = false; // rendered below, once per frame
            s_Image = new Texture2D(Width, Height, TextureFormat.RGB24, false);

            s_Folder = Path.Combine(OutputRoot, Current.name);
            if (Directory.Exists(s_Folder)) Directory.Delete(s_Folder, true);
            Directory.CreateDirectory(s_Folder);
            s_Frame = -SettleFrames;
            return true;
        }

        static void Step()
        {
            var sequence = Current;
            int frames = Mathf.RoundToInt(sequence.seconds * Fps);
            sequence.animate(s_Demo, s_Frame <= 0 || frames < 2 ? 0f : s_Frame / (float)(frames - 1));
            s_Demo.environment.TimeOverride = 2.0 + s_Frame / (double)Fps;
            s_Demo.environment.Tick();
            s_Demo.camera.Render();
            // The ambient probe and reflection of this frame light the next one.
            AsyncGPUReadback.WaitAllRequests();

            if (s_Frame >= 0)
            {
                var active = RenderTexture.active;
                RenderTexture.active = s_Target;
                s_Image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0, false);
                RenderTexture.active = active;
                if (s_Frame == 0) CheckNoMagenta(sequence.name);
                File.WriteAllBytes(Path.Combine(s_Folder, $"frame_{s_Frame:00000}.png"), s_Image.EncodeToPNG());
            }
            if (++s_Frame < frames) return;
            Debug.Log($"AGES-PASS sky.videos {sequence.name}: {frames} frames in {s_Folder} (TAA, {SettleFrames} settle frames)");
            EndSequence();
        }

        // Pure magenta is Unity's missing-shader colour: the frame was not rendered by URP.
        static void CheckNoMagenta(string name)
        {
            var pixels = s_Image.GetPixels32();
            int magenta = 0;
            foreach (var p in pixels)
                if (p.r == 255 && p.g == 0 && p.b == 255) magenta++;
            if (magenta > pixels.Length / 1000)
                throw new InvalidOperationException($"{name}: {magenta} magenta pixels in the first frame (a shader did not render)");
        }

        static void EndSequence()
        {
            s_Demo?.Destroy();
            s_Demo = null;
            if (s_Profile != null) UnityEngine.Object.DestroyImmediate(s_Profile);
            if (s_Target != null)
            {
                s_Target.Release();
                UnityEngine.Object.DestroyImmediate(s_Target);
            }
            if (s_Image != null) UnityEngine.Object.DestroyImmediate(s_Image);
            s_Profile = null;
            s_Target = null;
            s_Image = null;
        }

        static void Leave()
        {
            Time.captureFramerate = 0;
            s_Exiting = true;
            EditorApplication.ExitPlaymode();
        }

        static void Finish()
        {
            EditorApplication.update -= Update;
            SessionState.EraseBool(PendingKey);
            s_Rig?.Dispose();
            s_Rig = null;
            s_Sequences = null;
            if (s_Failed) Debug.LogError("AGES-FAIL sky.videos: see above");
            var then = s_Then;
            s_Then = null;
            if (then != null) then();
            else if (Application.isBatchMode) EditorApplication.Exit(s_Failed ? 1 : 0);
        }
    }
}
