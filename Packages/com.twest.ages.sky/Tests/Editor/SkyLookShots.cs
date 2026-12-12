// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Diagnostics;
using System.IO;
using System.Text;
using Ages.Sky.Components;
using Ages.Sky.Editor;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace Ages.Sky.Tests
{
    /// <summary>
    /// Renders the default sky (clear gradient, default clouds at midday and at dusk) through URP and writes screenshots.
    /// Runs only when AGES_SKY_SHOTS names an output folder; AGES_SKY_PREFIX names the files ("sky-before", "sky-after").
    /// </summary>
    public class SkyLookShots
    {
        sealed class Shot : IDisposable
        {
            public SkyRenderRig rig;
            public SkyDemoScene demo;
            public RenderTexture target;
            public Texture2D image;
            public AgesVolumetricClouds clouds;
            int _frame;

            public readonly int W, H;

            public Shot(bool withClouds, int width = 1600, int height = 900)
            {
                W = width; H = height;
                rig = new SkyRenderRig();
                rig.Asset.msaaSampleCount = 1;
                demo = rig.BuildDemo();
                demo.HideGeometry();
                if (withClouds) clouds = demo.AddClouds();
                var cam = demo.camera;
                cam.GetUniversalAdditionalCameraData().renderPostProcessing = true;
                cam.fieldOfView = 70f;
                var profile = ScriptableObject.CreateInstance<VolumeProfile>();
                profile.hideFlags = HideFlags.HideAndDontSave;
                profile.Add<Tonemapping>(true).mode.Override(TonemappingMode.Neutral);
                demo.root.AddComponent<Volume>().sharedProfile = profile;
                target = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { hideFlags = HideFlags.HideAndDontSave };
                target.Create();
                cam.targetTexture = target;
                cam.enabled = false;
                image = new Texture2D(W, H, TextureFormat.RGB24, false);
                cam.transform.position = new Vector3(0f, 2f, 0f);
            }

            /// <summary>Sun elevation and azimuth, and the camera looking toward <paramref name="lookAzimuth"/> raised by <paramref name="pitch"/> degrees.</summary>
            public void Pose(float sunElevation, float sunAzimuth, float lookAzimuth, float pitch)
            {
                demo.SetSun(sunElevation, sunAzimuth);
                demo.camera.transform.rotation = Quaternion.Euler(-pitch, lookAzimuth, 0f);
            }

            public void Settle(int frames = 70)
            {
                for (int i = 0; i < frames; i++)
                {
                    _frame++;
                    demo.environment.TimeOverride = 1.0 + _frame / 30.0;
                    demo.environment.Tick();
                    demo.camera.Render();
                    UnityEngine.Rendering.AsyncGPUReadback.WaitAllRequests();
                }
            }

            public Color32[] Pixels()
            {
                var active = RenderTexture.active;
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, W, H), 0, 0, false);
                RenderTexture.active = active;
                return image.GetPixels32();
            }

            public void Save(string folder, string name)
            {
                Pixels();
                File.WriteAllBytes(Path.Combine(folder, name + ".png"), image.EncodeToPNG());
                Debug.Log("AGES-INFO sky.shot " + name);
            }

            public void Dispose()
            {
                UnityEngine.Object.DestroyImmediate(image);
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
                rig.Dispose();
            }
        }

        [Test]
        public void TheClearSkyIsADeepBlueFadingToAPaleHorizon()
        {
            if (!SkySystem.TryGetBackend(out _)) Assert.Ignore("ages_sky is not available: " + SkySystem.Error);
            using (var s = new Shot(false, 320, 180))
            {
                s.Pose(40f, 150f, 150f, 12f);
                s.Settle(8);
                var px = s.Pixels();
                Color Mean(int y0, int y1, int x0, int x1)
                {
                    float r = 0, g = 0, b = 0; int n = 0;
                    for (int y = y0; y < y1; y++)
                        for (int x = x0; x < x1; x++) { var c = px[y * s.W + x]; r += c.r; g += c.g; b += c.b; n++; }
                    return new Color(r / n / 255f, g / n / 255f, b / n / 255f);
                }
                float Sat(Color c) { float m = Mathf.Max(c.r, c.g, c.b); return (m - Mathf.Min(c.r, c.g, c.b)) / m; }
                // Row 0 is the bottom of the image. The sun is near the top center; look away from it, top left.
                var zenith = Mean(s.H - 30, s.H - 6, 8, 80);
                var nearHorizon = Mean(s.H / 2 + 6, s.H / 2 + 14, 8, 80);
                Assert.Greater(zenith.b, zenith.g, "blue above green");
                Assert.Greater(zenith.g, zenith.r, "green above red");
                Assert.Greater(Sat(zenith), 0.42f, "the zenith is a deep, saturated blue, not a washed grey-blue");
                Assert.Greater(Sat(zenith), Sat(nearHorizon), "the sky fades to a paler band at the horizon");
            }
        }

        [Test]
        public void SkyScreenshots()
        {
            string folder = Environment.GetEnvironmentVariable("AGES_SKY_SHOTS");
            if (string.IsNullOrEmpty(folder)) Assert.Ignore("Set AGES_SKY_SHOTS to an output folder to render the sky screenshots.");
            if (!SkySystem.TryGetBackend(out _)) Assert.Ignore("ages_sky is not available: " + SkySystem.Error);
            string prefix = Environment.GetEnvironmentVariable("AGES_SKY_PREFIX") ?? "sky-after";
            Directory.CreateDirectory(folder);

            using (var s = new Shot(false))
            {
                s.Pose(40f, 150f, 150f, 12f);
                s.Settle(8);
                s.Save(folder, prefix + "-clear-gradient");
            }
            using (var s = new Shot(true))
            {
                s.Pose(40f, 150f, 330f, 6f);
                s.Settle();
                s.Save(folder, prefix + "-midday-horizon");
                s.Pose(40f, 150f, 330f, 32f);
                s.Settle(20);
                s.Save(folder, prefix + "-midday-up");
                s.Pose(9f, 250f, 250f, 5f);
                s.Settle();
                s.Save(folder, prefix + "-dusk-sunward");
                s.Pose(9f, 250f, 70f, 8f);
                s.Settle(20);
                s.Save(folder, prefix + "-dusk-away");
            }
            // Broken cloud seen from a rooftop: the view where a repeating pattern shows near the horizon.
            using (var s = new Shot(true))
            {
                s.clouds.EnsureDefaults();
                s.clouds.settings.model.coverage = 0.3f;
                s.clouds.MarkDirty();
                s.demo.camera.transform.position = new Vector3(0f, 25f, 0f);
                s.Pose(40f, 150f, 330f, 3f);
                s.Settle();
                s.Save(folder, prefix + "-broken-midday-horizon");
                s.Pose(9f, 250f, 250f, 3f);
                s.Settle();
                s.Save(folder, prefix + "-broken-dusk-horizon");

                // Frame cost of the horizon view (GPU wait every frame), median of five runs.
                var report = new StringBuilder();
                var runs = new double[5];
                for (int r = 0; r < runs.Length; r++)
                {
                    s.Settle(10);
                    var sw = Stopwatch.StartNew();
                    s.Settle(60);
                    runs[r] = sw.Elapsed.TotalMilliseconds / 60.0;
                }
                System.Array.Sort(runs);
                report.AppendLine($"GPU: {SystemInfo.graphicsDeviceName}, {s.W}x{s.H}");
                report.AppendLine($"Broken clouds at dusk, camera at the horizon: {runs[2]:0.00} ms/frame (median of 5, min {runs[0]:0.00}, max {runs[4]:0.00})");
                File.WriteAllText(Path.Combine(folder, prefix + "-performance.txt"), report.ToString());
                Debug.Log("AGES-INFO sky.perf " + report);
            }
        }
    }
}
