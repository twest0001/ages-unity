// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Ages.EditorKit;
using Ages.Physics.Demo;
using Ages.Physics.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Physics
{
    public static partial class Tests
    {
        /// <summary>
        /// Renders PNG frames of each sample scene at 1920x1080, 30 fps, into
        /// $AGES_VIDEO_DIR/&lt;scenario&gt;/ (needs graphics). $AGES_VIDEO_ONLY limits the list.
        /// </summary>
        public static void RecordVideos() => Exit(Videos());

        /// <summary>
        /// The videos, then the window screenshots (with a live world behind the
        /// debugger). Run without -quit: the screenshot pass exits by itself.
        /// </summary>
        public static void RecordVideosAndScreenshots()
        {
            Videos();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            PhysicsSampleScenes.Populate(AgesDemoScenario.Joints);
            AgesWindowCapture.CaptureDocs();
        }

        static bool Videos()
        {
            bool ok = true;
            string root = Environment.GetEnvironmentVariable("AGES_VIDEO_DIR") ??
                          Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "Videos", "ages", "phys", "frames");
            string only = Environment.GetEnvironmentVariable("AGES_VIDEO_ONLY");
            var shots = new (AgesDemoScenario scenario, float seconds)[]
            {
                (AgesDemoScenario.Stacking, 14), (AgesDemoScenario.Pile, 14), (AgesDemoScenario.Joints, 14),
                (AgesDemoScenario.Queries, 12), (AgesDemoScenario.Coexistence, 18), (AgesDemoScenario.HotSwap, 12),
            };
            foreach (var (scenario, seconds) in shots)
            {
                if (!string.IsNullOrEmpty(only) && only.IndexOf(scenario.ToString(), StringComparison.OrdinalIgnoreCase) < 0) continue;
                ok &= Check("phys.video " + scenario, () => Record(scenario, seconds, Path.Combine(root, scenario.ToString())));
            }
            return ok;
        }

        static string Record(AgesDemoScenario scenario, float seconds, string folder)
        {
            const int width = 1920, height = 1080, fps = 30;
            Directory.CreateDirectory(folder);
            var demo = Scene(scenario);
            var camera = Object.FindAnyObjectByType<Camera>();
            var target = new RenderTexture(width, height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            var picture = new Texture2D(width, height, TextureFormat.RGB24, false);
            var request = new RenderPipeline.StandardRequest { destination = target };
            Require(RenderPipeline.SupportsRenderRequest(camera, request), "the render pipeline does not take a render request");
            bool unity = scenario == AgesDemoScenario.Coexistence;
            if (unity) UnityEngine.Physics.simulationMode = SimulationMode.Script;
            bool swapped = false;
            string note = "";
            int frames = Mathf.RoundToInt(seconds * fps);
            try
            {
                for (int f = 0; f < frames; f++)
                {
                    for (int s = 0; s < 2; s++)
                    {
                        demo.Tick(Dt);
                        if (unity) UnityEngine.Physics.Simulate(Dt);
                        demo.World.Simulate(Dt);
                    }
                    if (scenario == AgesDemoScenario.HotSwap && !swapped && demo.Time >= demo.swapAt)
                    {
                        swapped = true;
                        var result = Ages.HotSwap.Swap(PhysSystem.Name);
                        Require(result != null && result.Succeeded, "the swap failed");
                        note = $", swap at frame {f} took {result.HostMilliseconds:F1} ms";
                    }
                    RenderPipeline.SubmitRenderRequest(camera, request);
                    var previous = RenderTexture.active;
                    RenderTexture.active = target;
                    picture.ReadPixels(new Rect(0, 0, width, height), 0, 0);
                    RenderTexture.active = previous;
                    File.WriteAllBytes(Path.Combine(folder, $"frame_{f:D5}.png"), picture.EncodeToPNG());
                }
            }
            finally
            {
                target.Release();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(picture);
            }
            return $"{frames} frames in {folder}{note}";
        }
    }
}
