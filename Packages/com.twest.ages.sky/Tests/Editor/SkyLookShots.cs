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

        static Color BandMean(Color32[] px, int w, int y0, int y1)
        {
            float r = 0, g = 0, b = 0; int n = 0;
            for (int y = y0; y < y1; y++)
                for (int x = 0; x < w; x++) { var c = px[y * w + x]; r += c.r; g += c.g; b += c.b; n++; }
            return new Color(r / n / 255f, g / n / 255f, b / n / 255f);
        }

        static float Difference(Color a, Color b) => Mathf.Abs(a.r - b.r) + Mathf.Abs(a.g - b.g) + Mathf.Abs(a.b - b.b);

        [Test]
        public void BoundaryFogCoversTheViewPastTheEdge()
        {
            if (!SkySystem.TryGetBackend(out _)) Assert.Ignore("ages_sky is not available: " + SkySystem.Error);
            using (var s = new Shot(false, 160, 90))
            {
                // No height fog: it is already opaque at the horizon, and the boundary fog sits behind it.
                s.demo.fog.settings.densityPerM = 0f;
                s.demo.fog.settings.secondDensityPerM = 0f;
                s.demo.fog.MarkDirty();
                s.Pose(40f, 150f, 150f, 2f);
                s.Settle(8);
                var off = s.Pixels();
                var cam = s.demo.camera.transform.position;
                s.demo.fog.settings.boundary = new SkyFogBoundarySettings
                {
                    enabled = true, center = cam, halfSizeM = new Vector2(60f, 60f), falloffM = 30f,
                    densityPerM = 0.05f, heightFalloffPerM = 0.01f, maxOpacity = 1f,
                };
                s.demo.fog.MarkDirty();
                s.Settle(8);
                var on = s.Pixels();
                // The horizon band looks through the box edge into the boundary fog; the top of the image climbs out of it.
                float horizon = Difference(BandMean(off, s.W, s.H / 2 - 8, s.H / 2 + 2), BandMean(on, s.W, s.H / 2 - 8, s.H / 2 + 2));
                Assert.Greater(horizon, 0.03f, "the boundary fog shows at the horizon");
                var fogged = BandMean(on, s.W, s.H / 2 - 8, s.H / 2 + 2);
                Assert.Greater(fogged.r + fogged.g + fogged.b, 0.05f, "not black (no NaN in the composite)");
            }
        }

        [Test]
        public void CloudsNearTheHorizonFadeIntoTheGroundFog()
        {
            if (!SkySystem.TryGetBackend(out _)) Assert.Ignore("ages_sky is not available: " + SkySystem.Error);
            using (var s = new Shot(true, 160, 90))
            {
                s.demo.camera.transform.position = new Vector3(0f, 150f, 0f);
                s.demo.fog.settings.densityPerM = 0.002f;
                s.demo.fog.MarkDirty();
                s.Pose(40f, 150f, 150f, 4f);
                s.clouds.enabled = false;
                s.Settle(12);
                var none = s.Pixels();
                s.clouds.enabled = true;
                s.Settle(12);
                var crisp = s.Pixels();
                if (Difference(BandMean(none, s.W, s.H / 2 - 2, s.H), BandMean(crisp, s.W, s.H / 2 - 2, s.H)) < 0.005f)
                    Assert.Inconclusive("the clouds do not draw on this device");
                s.demo.fog.settings.cloudHorizonFadeDeg = 10f;
                s.demo.fog.MarkDirty();
                s.Settle(12);
                var faded = s.Pixels();
                float near = Difference(BandMean(crisp, s.W, s.H / 2 - 2, s.H / 2 + 6), BandMean(faded, s.W, s.H / 2 - 2, s.H / 2 + 6));
                Assert.Greater(near, 0.01f, "clouds just above the horizon take the level ray's fog");
                var top = BandMean(faded, s.W, s.H - 10, s.H);
                Assert.Greater(top.r + top.g + top.b, 0.05f, "not black (no NaN in the cloud fog)");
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
