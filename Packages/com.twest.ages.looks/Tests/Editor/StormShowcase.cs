// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;
using Ages.Sky;
using Ages.Sky.Components;
using Ages.Sky.Editor;
using Ages.Storm;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;
using SkyLightComponent = Ages.Sky.Components.AgesSkyLight;

namespace Ages.Looks.Tests
{
    /// <summary>
    /// A small town with streets of lit houses, run through the storm director and the looks, rendered through URP
    /// with the sky. It writes the before and after screenshots and the frame cost at the peak of the storm.
    /// Runs only when AGES_STORM_SHOTS names an output folder (the normal test run skips it).
    /// </summary>
    public class StormShowcase
    {
        const int W = 1920, H = 1080;

        sealed class Town : IDisposable
        {
            public SkyRenderRig rig;
            public SkyDemoScene demo;
            public StormDirector director;
            public StormTimeline timeline;
            public LookBlender looks;
            public LookSet set;
            public StormLightsRestore lights;
            public StormPrecipitationDriver rain;
            public StormLightningDriver lightning;
            public StormWaterDriver water;
            public StormSkyDriver sky;
            public Transform flood;
            public RenderTexture target;
            public Texture2D image;
            public readonly List<Material> materials = new List<Material>();
            public double clock = 2.0;

            public void Dispose()
            {
                director.EndPreview();
                if (target != null) { target.Release(); Object.DestroyImmediate(target); }
                if (image != null) Object.DestroyImmediate(image);
                foreach (var m in materials) if (m != null) Object.DestroyImmediate(m);
                Object.DestroyImmediate(timeline);
                foreach (var s in set.slots) Object.DestroyImmediate(s.preset);
                Object.DestroyImmediate(set);
                rig.Dispose();
            }
        }

        static Material Lit(Town t, Color color, float smoothness = 0.15f, float metallic = 0f)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { hideFlags = HideFlags.HideAndDontSave };
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            m.SetFloat("_Metallic", metallic);
            t.materials.Add(m);
            return m;
        }

        static GameObject Box(Town t, Transform parent, string name, Vector3 pos, Vector3 scale, Material m, Vector3? euler = null)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.localPosition = pos;
            go.transform.localScale = scale;
            if (euler.HasValue) go.transform.localRotation = Quaternion.Euler(euler.Value);
            go.GetComponent<MeshRenderer>().sharedMaterial = m;
            return go;
        }

        static Town Build(StormType type)
        {
            var t = new Town { rig = new SkyRenderRig() };
            t.rig.Asset.msaaSampleCount = 1;
            t.demo = t.rig.BuildDemo();
            t.demo.HideGeometry();
            var clouds = t.demo.AddClouds();
            clouds.cloudQuality = SkyCloudQuality.High;
            clouds.noiseFilter = 0.75f;
            t.demo.SetSun(38f, 150f);
            var root = t.demo.root.transform;

            // Ground and roads.
            var grass = Lit(t, new Color(0.34f, 0.44f, 0.22f), 0.05f);
            var road = Lit(t, new Color(0.22f, 0.22f, 0.24f), 0.35f);
            Box(t, root, "Ground", new Vector3(60f, -0.05f, 60f), new Vector3(700f, 0.1f, 700f), grass);
            string[] streets = { "Maple Street", "Oak Street", "Pine Street" };
            var palette = new[]
            {
                new Color(0.78f, 0.72f, 0.62f), new Color(0.62f, 0.34f, 0.28f), new Color(0.5f, 0.6f, 0.68f),
                new Color(0.8f, 0.78f, 0.7f), new Color(0.55f, 0.65f, 0.5f), new Color(0.7f, 0.55f, 0.4f),
            };
            var roof = Lit(t, new Color(0.2f, 0.17f, 0.16f), 0.1f);
            var glow = Lit(t, new Color(0.08f, 0.08f, 0.08f), 0.8f);
            glow.EnableKeyword("_EMISSION");
            glow.SetColor("_EmissionColor", Color.white * 0.0f);
            glow.globalIlluminationFlags = MaterialGlobalIlluminationFlags.None;
            var townRoot = new GameObject("Town").transform;
            townRoot.SetParent(root, false);
            var rng = new StormRandom(3);
            for (int s = 0; s < 3; s++)
            {
                float z = s * 40f;
                Box(t, townRoot, streets[s] + " road", new Vector3(60f, 0.01f, z), new Vector3(150f, 0.04f, 7f), road);
                for (int side = -1; side <= 1; side += 2)
                    for (int i = 0; i < 7; i++)
                    {
                        float x = -5f + i * 17f;
                        float zz = z + side * 12f;
                        var house = new GameObject($"{streets[s]} house {i}{(side < 0 ? "a" : "b")}");
                        house.transform.SetParent(townRoot, false);
                        house.transform.localPosition = new Vector3(x, 0f, zz);
                        var wall = Lit(t, palette[(int)(rng.Value() * palette.Length) % palette.Length], 0.1f);
                        float w = rng.Range(8f, 10f), d = rng.Range(7f, 8.5f), h = rng.Range(4.5f, 6f);
                        Box(t, house.transform, "Walls", new Vector3(0f, h * 0.5f, 0f), new Vector3(w, h, d), wall);
                        Box(t, house.transform, "Roof L", new Vector3(0f, h + 1.1f, -d * 0.24f), new Vector3(w + 0.8f, 0.3f, d * 0.62f), roof, new Vector3(-28f, 0f, 0f));
                        Box(t, house.transform, "Roof R", new Vector3(0f, h + 1.1f, d * 0.24f), new Vector3(w + 0.8f, 0.3f, d * 0.62f), roof, new Vector3(28f, 0f, 0f));
                        float face = -side; // windows face the road
                        var renderers = new List<Renderer>();
                        for (int k = -1; k <= 1; k += 2)
                        {
                            var win = Box(t, house.transform, "Window", new Vector3(k * w * 0.25f, h * 0.5f + 0.4f, face * (d * 0.5f + 0.03f)), new Vector3(1.8f, 1.5f, 0.1f), glow);
                            renderers.Add(win.GetComponent<Renderer>());
                        }
                        var lamp = new GameObject("Lamp").AddComponent<Light>();
                        lamp.transform.SetParent(house.transform, false);
                        lamp.transform.localPosition = new Vector3(0f, h * 0.5f, face * (d * 0.5f - 1.2f));
                        lamp.type = LightType.Point; lamp.range = 14f; lamp.intensity = 2.2f; lamp.color = new Color(1f, 0.78f, 0.5f);
                        lamp.shadows = LightShadows.None;
                        var hl = house.AddComponent<StormHouseLight>();
                        hl.street = streets[s];
                        hl.glowRenderers = renderers.ToArray();
                        hl.glowColor = new Color(2.4f, 1.55f, 0.8f);
                    }
            }

            // Flood water: a plane that starts under the ground and rises with the storm.
            var waterMat = Lit(t, new Color(0.16f, 0.2f, 0.2f), 0.92f, 0.0f);
            t.flood = Box(t, root, "Flood water", new Vector3(60f, -0.2f, 40f), new Vector3(600f, 0.1f, 600f), waterMat).transform;

            // Camera, tonemapping, post processing and the look of a game camera.
            var cam = t.demo.camera;
            var cd = cam.GetUniversalAdditionalCameraData();
            cd.renderPostProcessing = true;
            cd.antialiasing = AntialiasingMode.None;
            cam.fieldOfView = 62f;
            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            profile.hideFlags = HideFlags.HideAndDontSave;
            profile.Add<Tonemapping>(true).mode.Override(TonemappingMode.Neutral);
            t.demo.root.AddComponent<Volume>().sharedProfile = profile;
            t.target = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { name = "Storm showcase", hideFlags = HideFlags.HideAndDontSave };
            t.target.Create();
            cam.targetTexture = t.target;
            cam.enabled = false;
            t.image = new Texture2D(W, H, TextureFormat.RGB24, false);

            // The storm.
            t.timeline = StormPresets.Create(type, 2024);
            var stormRoot = new GameObject("Storm");
            t.director = stormRoot.AddComponent<StormDirector>();
            t.director.timeline = t.timeline;
            t.director.playOnStart = false;
            t.sky = stormRoot.AddComponent<StormSkyDriver>();
            t.rain = stormRoot.AddComponent<StormPrecipitationDriver>();
            t.rain.follow = cam.transform;
            t.lightning = stormRoot.AddComponent<StormLightningDriver>();
            t.water = stormRoot.AddComponent<StormWaterDriver>();
            t.water.floodObjects = new[] { t.flood };
            t.water.scale = 0.45f;
            t.set = LookDefaults.CreateSet();
            t.looks = stormRoot.AddComponent<LookBlender>();
            t.looks.looks = t.set;
            t.lights = stormRoot.AddComponent<StormLightsRestore>();
            var origin = new GameObject("Power station").transform;
            origin.SetParent(stormRoot.transform);
            origin.position = new Vector3(-40f, 0f, 0f);
            t.lights.origin = origin;
            return t;
        }

        // Camera angles: street level, and a wide high view of the whole town.
        static void Street(Town t) => Aim(t, new Vector3(-26f, 3.4f, -3.5f), new Vector3(60f, 5f, 4f));
        static void Dusk(Town t) => Aim(t, new Vector3(90f, 14f, 40f), new Vector3(-60f, 24f, -20f));
        static void Wide(Town t) => Aim(t, new Vector3(-62f, 34f, -58f), new Vector3(55f, 2f, 40f));
        static void Aim(Town t, Vector3 from, Vector3 at)
        {
            t.demo.camera.transform.position = from;
            t.demo.camera.transform.rotation = Quaternion.LookRotation(at - from);
        }

        static void Frame(Town t, float rainStep = 0.033f)
        {
            t.clock += 1.0 / 30.0;
            t.demo.environment.TimeOverride = t.clock;
            t.demo.environment.Tick();
            t.rain.ManualUpdate(rainStep);
            t.demo.camera.Render();
            AsyncGPUReadback.WaitAllRequests();
        }

        static void Settle(Town t, int frames = 14)
        {
            for (int i = 0; i < frames; i++) Frame(t);
        }

        static void Save(Town t, string folder, string name)
        {
            var active = RenderTexture.active;
            RenderTexture.active = t.target;
            t.image.ReadPixels(new Rect(0, 0, W, H), 0, 0, false);
            RenderTexture.active = active;
            File.WriteAllBytes(Path.Combine(folder, name + ".png"), t.image.EncodeToPNG());
            Debug.Log("AGES-INFO storm.shot " + name);
        }

        static void At(Town t, float seconds, bool rainWarm = true)
        {
            t.director.BeginPreview();
            t.director.Scrub(seconds);
            if (rainWarm) for (int i = 0; i < 40; i++) t.rain.ManualUpdate(0.04f);
        }

        static double Cost(Town t, int frames = 60)
        {
            Settle(t, 6);
            var sw = Stopwatch.StartNew();
            for (int i = 0; i < frames; i++) Frame(t);
            sw.Stop();
            return sw.Elapsed.TotalMilliseconds / frames;
        }

        [Test]
        public void ShowcaseScreenshotsAndFrameCost()
        {
            string folder = Environment.GetEnvironmentVariable("AGES_STORM_SHOTS");
            if (string.IsNullOrEmpty(folder)) Assert.Ignore("Set AGES_STORM_SHOTS to an output folder to render the showcase.");
            Directory.CreateDirectory(folder);
            var report = new StringBuilder();
            report.AppendLine($"GPU: {SystemInfo.graphicsDeviceName}, API {SystemInfo.graphicsDeviceType}, {W}x{H}, edit-mode camera render with GPU wait per frame");

            // ---- Thunderstorm in the town ----------------------------------------------------------------
            using (var t = Build(StormType.Thunderstorm))
            {
                var tl = t.timeline;
                int peak = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                int build = tl.phases.FindIndex(p => p.kind == StormPhaseKind.BuildUp);
                int after = tl.phases.Count - 1;
                float peakT = tl.PhaseStart(peak) + 60f;

                Street(t);
                // Before: the scene as authored, no storm at all.
                Settle(t, 20);
                Save(t, folder, "storm-01-before-clear-day");
                double baseline = Cost(t);
                report.AppendLine($"Authored scene (no storm): {baseline:0.0} ms/frame");

                At(t, 8f); Settle(t); Save(t, folder, "storm-02-calm-afternoon");
                At(t, tl.PhaseStart(build) + 90f); Settle(t); Save(t, folder, "storm-03-build-up");

                At(t, peakT); Settle(t); Save(t, folder, "storm-04-peak-rain-dark");
                report.AppendLine($"Peak storm (rain, dark look, clouds, 42 lit houses): {Cost(t):0.0} ms/frame");

                // Lightning: render inside the flash.
                t.lightning.TriggerStrike(new StormStrike(peakT, 60f, 700f, 1f, 1));
                Thread.Sleep(90);
                t.lightning.ManualUpdate(0.09f);
                Frame(t);
                Save(t, folder, "storm-05-lightning-flash");
                Thread.Sleep(300); t.lightning.ManualUpdate(0.3f);

                // The same peak without looks, and with: the looks are the difference.
                t.looks.enabled = false;
                Settle(t);
                Save(t, folder, "storm-06-peak-without-looks");
                double noLooks = Cost(t);
                t.looks.enabled = true;
                At(t, peakT); Settle(t);
                Save(t, folder, "storm-07-peak-with-looks");
                report.AppendLine($"Peak storm without looks: {noLooks:0.0} ms/frame, with looks: {Cost(t):0.0} ms/frame");

                // Aftermath: power out, the wave, dusk with the lights back.
                Wide(t);
                At(t, tl.PhaseStart(after) + 0.5f); Settle(t, 30); Save(t, folder, "storm-08-aftermath-power-out");
                At(t, tl.PhaseStart(after) + 5f); Settle(t, 20); Save(t, folder, "storm-09-lights-wave-start");
                At(t, tl.PhaseStart(after) + 9.5f); Settle(t, 20); Save(t, folder, "storm-10-lights-wave-middle");
                Dusk(t); At(t, tl.PhaseStart(after) + 80f); Settle(t, 70); Save(t, folder, "storm-11-dusk-lights-back");
                Street(t);
                Settle(t, 70); Save(t, folder, "storm-12-dusk-street-level");
                report.AppendLine($"Lights restore takes about {t.lights.RestoreDuration:0} s for {t.lights.HouseCount} houses");
            }

            // ---- Hurricane: the eye and the back wall ----------------------------------------------------
            using (var t = Build(StormType.Hurricane))
            {
                var tl = t.timeline;
                int peak = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                int eye = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Eye);
                int back = tl.phases.FindIndex(p => p.kind == StormPhaseKind.BackWall);
                Street(t);
                At(t, tl.PhaseStart(peak) + 100f); Settle(t); Save(t, folder, "hurricane-1-eyewall");
                report.AppendLine($"Hurricane eyewall: {Cost(t):0.0} ms/frame");
                At(t, tl.PhaseStart(eye) + 40f); Settle(t); Save(t, folder, "hurricane-2-eye-blue-sky");
                At(t, tl.PhaseStart(back) + 80f); Settle(t); Save(t, folder, "hurricane-3-back-wall");
            }

            // ---- Flood ----------------------------------------------------------------------------------
            using (var t = Build(StormType.Flood))
            {
                var tl = t.timeline;
                int peak = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                Street(t);
                At(t, tl.PhaseStart(peak) + 180f); Settle(t); Save(t, folder, "flood-1-water-rising");
                report.AppendLine($"Flood peak: {Cost(t):0.0} ms/frame (water at {t.water.CurrentLevelM:0.00} m)");
            }

            File.WriteAllText(Path.Combine(folder, "storm-performance.txt"), report.ToString());
            Debug.Log("AGES-INFO storm.report\n" + report);
            Assert.Pass(report.ToString());
        }
    }
}
