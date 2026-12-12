// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages;
using Ages.EditorKit;
using Ages.Sky.Components;
using Ages.Sky.Rendering;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// Batch checks of the Unity side:
    /// -executeMethod Ages.Sky.Editor.AgesSkyValidators.RunAll prints one
    /// AGES-PASS or AGES-FAIL line each and exits non-zero on a failure.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class AgesSkyValidators
    {
        const int Width = 320, Height = 180;
        static int s_Failures;

        [MenuItem("Tools/AGES/Sky/Run Validators")]
        public static void RunAll()
        {
            if (!RunChecks() && Application.isBatchMode) EditorApplication.Exit(1);
        }

        /// <summary>Runs every check and prints a line for each; false when any failed.</summary>
        public static bool RunChecks()
        {
            s_Failures = 0;
            Run("HeaderBindingSizes", HeaderBindingSizes);
            Run("SettingsMapToNative", SettingsMapToNative);
            Run("PresetsLoad", PresetsLoad);
            Run("TransmittanceLutMatchesCpu", TransmittanceLutMatchesCpu);
            Run("SkyRendersNoNaN", SkyRendersNoNaN);
            Run("CloudShadowsDarkenGround", CloudShadowsDarkenGround);
            Run("SurfaceShadowStrength", SurfaceShadowStrength);
            Run("CloudsLitByLocalLights", CloudsLitByLocalLights);
            Run("StaticSceneIsStable", StaticSceneIsStable);
            Run("CloudsConvergeWhenStill", CloudsConvergeWhenStill);
            Run("CloudQualityLevels", CloudQualityLevels);
            Run("CloudInspectorHasQualityControls", CloudInspectorHasQualityControls);
            // The cloud track's own GPU checks; each prints its details.
            Run("CloudShadowTemporal", () => Passed(NoiseGen.AgesSkyCloudShadowTemporalValidate.Evaluate()));
            Run("CloudFeatures", () => Passed(NoiseGen.AgesSkyCloudFeatureValidate.Evaluate()));
            Run("HotSwapNoPop", HotSwapNoPop);
            Run("UnitsInvariance", UnitsInvariance);
            if (!AgesEditorAudit.Print(SkySystem.Package)) s_Failures++;
            if (Application.isBatchMode && !AgesWindowCapture.OpenEachWindow()) s_Failures++;
            Debug.Log(s_Failures == 0 ? "AGES-PASS sky unity: all checks" : $"AGES-FAIL sky unity: {s_Failures} check(s)");
            return s_Failures == 0;
        }

        static void Run(string name, Func<string> check)
        {
            try
            {
                string detail = check();
                Debug.Log($"AGES-PASS {name}" + (string.IsNullOrEmpty(detail) ? "" : $" ({detail})"));
            }
            catch (Exception e)
            {
                s_Failures++;
                Debug.Log($"AGES-FAIL {name}: {e.Message}\n{e.StackTrace}");
            }
        }

        static string Passed(bool ok)
        {
            Require(ok, "see its AGES-FAIL lines above");
            return "";
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        // ---- bindings and presets ---------------------------------------------

        static string HeaderBindingSizes()
        {
            int count = 0;
            foreach (var (name, type, size) in AgesSkyH.Structs)
            {
                if (size == 0) continue;
                int actual = UnsafeUtility.SizeOf(type);
                Require(actual == size, $"{name} is {actual} bytes in C#, {size} in the header");
                count++;
            }
            Require(SkySystem.TryGetBackend(out var backend), "ages_sky did not load: " + SkySystem.Error);
            // The flat constant buffer the shaders declare must cover the native one exactly.
            int flat = 0;
            foreach (var (_, floats) in FlatConstants()) flat += floats * 4;
            int native = UnsafeUtility.SizeOf<AgesSkyGpuConstants>();
            Require(flat == native, $"ages_sky_constants.g.hlsl declares {flat} bytes, the library writes {native}; run scripts/gen_sky_hlsl.py");
            return $"{count} structs, {flat}-byte constant block, library loaded";
        }

        // The fields of the flat constant buffer the shaders declare, in order, with their float counts.
        static IEnumerable<(string name, int floats)> FlatConstants()
        {
            var path = "Packages/com.twest.ages.sky/ShaderLibrary/Generated/ages_sky_constants.g.hlsl";
            foreach (System.Text.RegularExpressions.Match m in System.Text.RegularExpressions.Regex.Matches(
                         System.IO.File.ReadAllText(path), @"^\s+(float4x4|float4|uint4) AgesSkyCb_(\w+)(?:\[(\w+)\])?;",
                         System.Text.RegularExpressions.RegexOptions.Multiline))
            {
                int elements = m.Groups[3].Success ? ArrayLength(m.Groups[3].Value) : 1;
                yield return (m.Groups[2].Value, elements * (m.Groups[1].Value == "float4x4" ? 16 : 4));
            }
        }

        static int ArrayLength(string text)
        {
            if (int.TryParse(text, out int n)) return n;
            var field = typeof(AgesSkyH).GetField(text);
            Require(field != null, "unknown array length " + text);
            return System.Convert.ToInt32(field.GetRawConstantValue());
        }

        static string SettingsMapToNative()
        {
            Require(SkySystem.TryGetBackend(out var b), "ages_sky did not load: " + SkySystem.Error);
            Roundtrip<Ages.Sky.AgesSkyAtmosphere>(new SkyAtmosphereSettings(), n => { b.api.default_atmosphere(b.ctx, (Ages.Sky.AgesSkyAtmosphere*)n); });
            Roundtrip<AgesSkyHeightFog>(new SkyHeightFogSettings(), n => { b.api.default_height_fog(b.ctx, (AgesSkyHeightFog*)n); });
            Roundtrip<AgesSkyClouds>(new SkyCloudSettings(), n => { b.api.default_clouds(b.ctx, (AgesSkyClouds*)n); });
            Roundtrip<Ages.Sky.AgesSkyLight>(new SkyLightSettings(), n => { b.api.default_light(b.ctx, (Ages.Sky.AgesSkyLight*)n); });
            Roundtrip<AgesSkyFogVolumeDesc>(new SkyFogVolumeSettings(), n => { b.api.default_fog_volume(b.ctx, (AgesSkyFogVolumeDesc*)n); });
            var q = new Ages.Sky.AgesSkyQuality { size = (uint)sizeof(Ages.Sky.AgesSkyQuality), version = AgesSkyH.AGES_SKY_QUALITY_VERSION };
            AgesCore.Check(b.api.quality_preset(b.ctx, 0, &q), "quality_preset");
            var settings = new SkyQualitySettings();
            NativeMap.FromNative(q, settings);
            NativeMap.ToNative(settings, ref q);
            return "";
        }

        // Defaults to the settings class and back must give the same bytes (colours
        // and angles within rounding).
        static void Roundtrip<T>(object settings, Action<IntPtr> defaults) where T : unmanaged
        {
            T native = default;
            *(uint*)&native = 0;
            var p = &native;
            Prepare(p);
            defaults((IntPtr)p);
            NativeMap.FromNative(native, settings);
            T again = native;
            NativeMap.ToNative(settings, ref again);
            var a = (float*)&native;
            var c = (float*)&again;
            for (int i = 0; i < sizeof(T) / 4; i++)
            {
                if (((uint*)a)[i] == ((uint*)c)[i]) continue;
                Require(Mathf.Abs(a[i] - c[i]) <= 1e-4f * Mathf.Max(1f, Mathf.Abs(a[i])),
                    $"{typeof(T).Name} word {i}: {a[i]} became {c[i]}");
            }
        }

        // The default_* calls read size and version of versioned structs.
        static void Prepare<T>(T* p) where T : unmanaged
        {
            var type = typeof(T);
            if (type.GetField("size") == null) return;
            ((uint*)p)[0] = (uint)sizeof(T);
            ((uint*)p)[1] = 1u;
        }

        static string PresetsLoad()
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            foreach (SkyQualityPreset preset in Enum.GetValues(typeof(SkyQualityPreset)))
            {
                demo.environment.qualityPreset = preset;
                demo.environment.MarkDirty();
                var image = SkyRenderRig.Capture(demo, 64, 36, 2);
                Require(image.Length == 64 * 36, "no image for " + preset);
            }
            foreach (SkyPresetKind kind in Enum.GetValues(typeof(SkyPresetKind)))
            {
                var clouds = demo.root.AddComponent<AgesVolumetricClouds>();
                SkyPresets.Fill(kind, demo.atmosphere.settings, demo.fog.settings, clouds.settings);
                demo.atmosphere.MarkInitialised();
                demo.fog.MarkInitialised();
                clouds.MarkInitialised();
                var image = SkyRenderRig.Capture(demo, 64, 36, 2);
                CheckFinite(image, kind.ToString());
                UnityEngine.Object.DestroyImmediate(clouds);
            }
            int assets = 0;
            foreach (var guid in AssetDatabase.FindAssets("t:AgesSkyPreset"))
            {
                var preset = AssetDatabase.LoadAssetAtPath<AgesSkyPreset>(AssetDatabase.GUIDToAssetPath(guid));
                Require(preset != null && preset.EnsureFilled(), "preset asset does not load: " + guid);
                assets++;
            }
            return $"4 quality presets, 4 sky presets, {assets} preset assets";
        }

        static void CheckFinite(Color[] image, string what)
        {
            for (int i = 0; i < image.Length; i++)
            {
                var c = image[i];
                if (float.IsNaN(c.r + c.g + c.b) || float.IsInfinity(c.r + c.g + c.b) || c.r < 0f || c.g < 0f || c.b < 0f)
                    throw new InvalidOperationException($"{what}: pixel {i} is ({c.r}, {c.g}, {c.b})");
            }
        }

        // ---- the transmittance LUT against a converged integration ------------

        // The shader against its own quadrature: half-float storage of the square root.
        const float SameQuadratureTolerance = 0.003f;
        // 10 samples a ray against a converged integral: measured worst 0.046, mean 0.011.
        const float TransmittanceTolerance = 0.05f, TransmittanceMeanTolerance = 0.013f;
        // AGES_SKY_DEFAULT_SAMPLE_OFFSET in the integration shader.
        const double ShaderSampleOffset = 0.3;

        static string TransmittanceLutMatchesCpu()
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            SkyRenderRig.Capture(demo, 64, 36, 2);
            var state = demo.environment.GetView(demo.camera, AgesSkyH.AGES_SKY_VIEW_MAIN);
            var gpu = (SkyViewGpu)state.Gpu;
            var a = state.Constants[0].atmosphere;
            var lut = SkyRenderRig.Read(gpu.Transmittance);
            int w = gpu.Transmittance.width, h = gpu.Transmittance.height;

            double bottom = a.radii.x, top = a.radii.y;
            double hMax = Math.Sqrt(top * top - bottom * bottom);
            // Two references: the shader's own quadrature (does the shader compute what it
            // should) and a converged integral (how far that quadrature is from the truth).
            int steps = (int)a.sample_counts.w;
            float worst = 0f, sum = 0f, worstSame = 0f;
            for (int y = 0; y < h; y++)
            {
                double xr = (y + 0.5) / h;
                double rho = hMax * xr;
                double r = Math.Sqrt(rho * rho + bottom * bottom);
                for (int x = 0; x < w; x++)
                {
                    double xmu = (x + 0.5) / w;
                    double dMin = top - r, dMax = rho + hMax;
                    double d = dMin + xmu * (dMax - dMin);
                    double mu = d == 0 ? 1 : Math.Max(-1, Math.Min(1, (hMax * hMax - rho * rho - d * d) / (2 * r * d)));
                    var exact = Transmittance(a, r, mu, 4000, 0.5);
                    var same = Transmittance(a, r, mu, steps, ShaderSampleOffset);
                    var texel = lut[y * w + x];
                    for (int c = 0; c < 3; c++)
                    {
                        float error = Mathf.Abs((float)exact[c] - texel[c] * texel[c]);
                        sum += error;
                        worst = Mathf.Max(worst, error);
                        worstSame = Mathf.Max(worstSame, Mathf.Abs((float)same[c] - texel[c] * texel[c]));
                    }
                }
            }
            float mean = sum / (w * h * 3);
            string detail = $"{w}x{h}: against the same {steps} samples worst {worstSame:F5} (limit {SameQuadratureTolerance}); " +
                            $"against a converged integral worst {worst:F4} (limit {TransmittanceTolerance}), mean {mean:F5} (limit {TransmittanceMeanTolerance})";
            Require(worstSame <= SameQuadratureTolerance && worst <= TransmittanceTolerance && mean <= TransmittanceMeanTolerance, detail);
            return detail;
        }

        // Transmittance from radius r (km) along cosine mu to the ground or the top of
        // the atmosphere: samples at (i + offset) of equal steps.
        static double[] Transmittance(AgesSkyGpuAtmosphere a, double r, double mu, int steps, double offset)
        {
            double bottom = a.radii.x, top = a.radii.y;
            double groundDisc = r * r * (mu * mu - 1) + bottom * bottom;
            double distance = groundDisc >= 0 && mu < 0
                ? -r * mu - Math.Sqrt(groundDisc)
                : -r * mu + Math.Sqrt(Math.Max(0, r * r * (mu * mu - 1) + top * top));
            double dt = distance / steps;
            var depth = new double[3];
            for (int i = 0; i < steps; i++)
            {
                double t = (i + offset) * dt;
                double height = Math.Max(0, Math.Sqrt(r * r + t * t + 2 * r * mu * t) - bottom);
                double mie = Math.Exp(a.mie_scattering.w * height);
                double ray = Math.Exp(a.rayleigh.w * height);
                var o = a.absorption_density;
                double ozone = height < a.absorption.w ? o.y * height + o.x : o.w * height + o.z;
                ozone = Math.Max(0, Math.Min(1, ozone));
                depth[0] += (mie * a.mie_extinction.x + ray * a.rayleigh.x + ozone * a.absorption.x) * dt;
                depth[1] += (mie * a.mie_extinction.y + ray * a.rayleigh.y + ozone * a.absorption.y) * dt;
                depth[2] += (mie * a.mie_extinction.z + ray * a.rayleigh.z + ozone * a.absorption.z) * dt;
            }
            return new[] { Math.Exp(-depth[0]), Math.Exp(-depth[1]), Math.Exp(-depth[2]) };
        }

        // ---- images ------------------------------------------------------------

        static string SkyRendersNoNaN()
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            int images = 0;
            Color[] clear = null;
            float visible = 0f;
            foreach (bool clouds in new[] { false, true })
            {
                var layer = clouds ? demo.AddClouds() : null;
                for (int elevation = -10; elevation <= 90; elevation += 10)
                {
                    demo.SetSun(elevation, 20f);
                    var image = SkyRenderRig.Capture(demo, Width, Height, 3);
                    SavePng(image, $"sun_{elevation:+00;-00;+00}{(clouds ? "_clouds" : "")}");
                    CheckFinite(image, $"sun {elevation} deg, clouds {clouds}");
                    if (elevation == 40)
                    {
                        if (!clouds) clear = image;
                        else visible = Difference(clear, image).mean;
                    }
                    float sky = Mean(image, Width, Height, 0.8f, 1f);
                    if (elevation >= 10) Require(sky > 0.01f, $"sun {elevation} deg: the sky is black ({sky})");
                    images++;
                }
                if (layer != null) UnityEngine.Object.DestroyImmediate(layer);
            }
            Require(visible > 1f / 255f, $"the cloud layer does not show: mean difference {visible * 255f:F2}/255");
            return $"{images} images, clouds change the sun-40 frame by {visible * 255f:F1}/255 on average";
        }

        // Mean brightness of the rows between two heights (0 bottom, 1 top).
        static float Mean(Color[] image, int width, int height, float from, float to)
        {
            float sum = 0f;
            int count = 0;
            for (int y = (int)(from * height); y < (int)(to * height); y++)
                for (int x = 0; x < width; x++, count++)
                {
                    var c = image[y * width + x];
                    sum += (c.r + c.g + c.b) / 3f;
                }
            return sum / Mathf.Max(count, 1);
        }

        // The image as an 8-bit display would show it, in native/out/validation/.
        static void SavePng(Color[] image, string name)
        {
            var texture = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            var pixels = new Color[image.Length];
            for (int i = 0; i < image.Length; i++)
                pixels[i] = new Color(Display(image[i].r), Display(image[i].g), Display(image[i].b));
            texture.SetPixels(pixels);
            texture.Apply();
            System.IO.Directory.CreateDirectory("native/out/validation");
            System.IO.File.WriteAllBytes($"native/out/validation/{name}.png", texture.EncodeToPNG());
            UnityEngine.Object.DestroyImmediate(texture);
        }

        // Largest difference of two images in display space (0..1).
        static (float worst, float mean) Difference(Color[] a, Color[] b)
        {
            float worst = 0f, sum = 0f;
            for (int i = 0; i < a.Length; i++)
                for (int c = 0; c < 3; c++)
                {
                    float d = Mathf.Abs(Display(a[i][c]) - Display(b[i][c]));
                    worst = Mathf.Max(worst, d);
                    sum += d;
                }
            return (worst, sum / (a.Length * 3));
        }

        // What an 8-bit display would show: highlights compressed, sRGB encoded.
        static float Display(float linear) => Mathf.LinearToGammaSpace(linear / (1f + linear));

        // Surface Shadow on the sky light blends the cloud shadow on the ground towards none: 0 leaves the ground as bright
        // as without cloud shadows, 0.5 in between.
        static string SurfaceShadowStrength()
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            var clouds = demo.AddClouds();
            clouds.settings.model.coverage = 0.75f;
            clouds.MarkInitialised();
            demo.SetSun(60f, 30f);
            demo.camera.transform.SetPositionAndRotation(new Vector3(0f, 900f, 0f), Quaternion.Euler(70f, 0f, 0f));
            var light = demo.sun.GetComponent<Ages.Sky.Components.AgesSkyLight>();
            Require(light != null, "the demo sun has no AGES Sky Light");

            demo.environment.cloudShadowsOnSurfaces = false;
            float none = Mean(SkyRenderRig.Capture(demo, Width, Height, 12), Width, Height, 0f, 1f);
            demo.environment.cloudShadowsOnSurfaces = true;
            float Ground(float strength)
            {
                light.settings.cloudShadowOnSurfaceStrength = strength;
                return Mean(SkyRenderRig.Capture(demo, Width, Height, 12), Width, Height, 0f, 1f);
            }
            float full = Ground(1f), half = Ground(0.5f), off = Ground(0f);
            string detail = $"ground mean: no cloud shadows {none:F4}, Surface Shadow 1 {full:F4}, 0.5 {half:F4}, 0 {off:F4}";
            Require(full < none * 0.97f, detail);
            Require(half > full * 1.01f && half < none, detail);
            Require(Mathf.Abs(off - none) <= none * 0.01f, detail);
            return detail;
        }

        // The same view of the ground with and without the sun's cloud cookie.
        static string CloudShadowsDarkenGround()
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            var clouds = demo.AddClouds();
            clouds.settings.model.coverage = 0.75f;
            clouds.MarkInitialised();
            demo.SetSun(60f, 30f);
            demo.camera.transform.SetPositionAndRotation(new Vector3(0f, 900f, 0f), Quaternion.Euler(70f, 0f, 0f));

            demo.environment.cloudShadowsOnSurfaces = false;
            var without = SkyRenderRig.Capture(demo, Width, Height, 12);
            demo.environment.cloudShadowsOnSurfaces = true;
            var with = SkyRenderRig.Capture(demo, Width, Height, 12);
            SavePng(without, "ground_without_cloud_shadows");
            SavePng(with, "ground_with_cloud_shadows");

            float lit = Mean(without, Width, Height, 0f, 1f), shaded = Mean(with, Width, Height, 0f, 1f);
            var view = demo.environment.GetView(demo.camera, AgesSkyH.AGES_SKY_VIEW_MAIN);
            string detail = $"ground mean {shaded:F4} with cloud shadows, {lit:F4} without; " +
                            $"passes 0x{view.Output.passes:X}, sun cookie {(demo.sun.cookie != null ? demo.sun.cookie.name : "none")}";
            Require(shaded < lit * 0.97f, detail);
            return detail;
        }

        // URP point lights through the local light hook: at night, a light under the
        // cloud base must brighten the clouds seen from below.
        static string CloudsLitByLocalLights()
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            demo.HideGeometry();
            var clouds = demo.AddClouds();
            clouds.settings.model.coverage = 0.9f;
            clouds.MarkInitialised();
            demo.SetSun(-20f, 30f);

            var quality = ScriptableObject.CreateInstance<Ages.Sky.Components.AgesSkyQuality>();
            try
            {
                Require(SkySystem.TryGetBackend(out var b), "ages_sky did not load: " + SkySystem.Error);
                var q = new Ages.Sky.AgesSkyQuality { size = (uint)sizeof(Ages.Sky.AgesSkyQuality), version = AgesSkyH.AGES_SKY_QUALITY_VERSION };
                AgesCore.Check(b.api.quality_preset(b.ctx, (int)SkyQualityPreset.Desktop, &q), "quality_preset");
                quality.preset = SkyQualityPreset.Desktop;
                quality.customise = true;
                NativeMap.FromNative(q, quality.settings);
                quality.settings.cloudFlags |= CloudQualityFlags.LocalLights;
                quality.MarkDirty();
                demo.environment.quality = quality;

                float baseM = clouds.settings.layerBottomAltitudeKm * 1000f;
                demo.camera.transform.SetPositionAndRotation(new Vector3(0f, 2f, 0f), Quaternion.Euler(-80f, 0f, 0f));
                var lightObject = new GameObject("Cloud test light");
                lightObject.transform.SetParent(demo.root.transform, false);
                lightObject.transform.position = new Vector3(0f, baseM - 300f, 400f);
                var point = lightObject.AddComponent<Light>();
                point.type = LightType.Point;
                point.range = 6000f;
                point.intensity = 4.0e6f;
                point.shadows = LightShadows.None;

                point.enabled = false;
                var dark = SkyRenderRig.Capture(demo, Width, Height, 12);
                point.enabled = true;
                var lit = SkyRenderRig.Capture(demo, Width, Height, 12);
                SavePng(dark, "clouds_local_light_off");
                SavePng(lit, "clouds_local_light_on");

                float off = Mean(dark, Width, Height, 0f, 1f), on = Mean(lit, Width, Height, 0f, 1f);
                string detail = $"cloud view mean {on:F5} with a point light under the cloud base, {off:F5} without; " +
                                $"cloud flags 0x{demo.environment.QualityBlock.cloud_flags:X}";
                Require(on > off * 1.05f + 1e-5f, detail);
                return detail;
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(quality);
            }
        }

        // Nothing moves: consecutive frames of a settled view must agree. Clouds keep
        // the grain of their temporal sampling, so they get the same wider limit as
        // in HotSwapNoPop.
        static string StaticSceneIsStable()
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            demo.SetSun(25f, 20f);
            var detail = new List<string>();
            bool ok = true;
            var target = SkyRenderRig.HdrTarget(Width, Height);
            try
            {
                foreach (bool clouds in new[] { false, true })
                {
                    if (clouds) demo.AddClouds();
                    for (int i = 0; i < 32; i++) SkyRenderRig.Render(demo, target, 1.0);
                    var a = SkyRenderRig.Read(target);
                    SkyRenderRig.Render(demo, target, 1.0);
                    var b = SkyRenderRig.Read(target);
                    string name = clouds ? "clouds" : "clear";
                    SavePng(a, $"static_{name}_a");
                    SavePng(b, $"static_{name}_b");
                    var (worst, mean) = Difference(a, b);
                    float limit = clouds ? 2f : 1f;
                    detail.Add($"{name}: mean {mean * 255f:F3}/255 (limit {limit}), worst {worst * 255f:F1}/255");
                    ok &= mean < limit / 255f;
                }
                string all = "frame to frame; " + string.Join("; ", detail);
                Require(ok, all);
                return all;
            }
            finally
            {
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }

        // A still camera: the clouds start noisy and the history averages the noise out. Compares how much
        // each pixel flickers over eight frames early on and once settled. AGES_SKY_CONVERGE_DIR (optional)
        // is a folder for the first and the settled image.
        public static string CloudsConvergeWhenStill()
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            demo.SetSun(35f, 60f);
            demo.AddClouds();
            const int W = 640, H = 360;
            var target = SkyRenderRig.HdrTarget(W, H);
            try
            {
                SkyRenderRig.Render(demo, target, 1.0);
                var first = SkyRenderRig.Read(target);
                var early = new List<Color[]>();
                for (int i = 1; i < 12; i++)
                {
                    SkyRenderRig.Render(demo, target, 1.0);
                    if (i >= 4) early.Add(SkyRenderRig.Read(target));
                }
                for (int i = 12; i < ConvergeFrames; i++) SkyRenderRig.Render(demo, target, 1.0);
                var settled = new List<Color[]>();
                for (int i = 0; i < 8; i++)
                {
                    SkyRenderRig.Render(demo, target, 1.0);
                    settled.Add(SkyRenderRig.Read(target));
                }
                float before = Flicker(early, W, H), after = Flicker(settled, W, H);
                string dir = System.Environment.GetEnvironmentVariable("AGES_SKY_CONVERGE_DIR");
                if (!string.IsNullOrEmpty(dir))
                {
                    System.IO.Directory.CreateDirectory(dir);
                    SaveImage(first, W, H, System.IO.Path.Combine(dir, "clouds_first_frame.png"));
                    SaveImage(early[0], W, H, System.IO.Path.Combine(dir, "clouds_frame_04.png"));
                    SaveImage(settled[7], W, H, System.IO.Path.Combine(dir, "clouds_settled.png"));
                }
                string detail = $"flicker over 8 frames: early {before * 255f:F2}/255, settled {after * 255f:F2}/255";
                Require(after < 1.5f / 255f, "a still camera does not settle: " + detail);
                Require(after <= before, "settling made the flicker worse: " + detail);
                return detail;
            }
            finally
            {
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }

        const int ConvergeFrames = (int)SkyCloudQualityMap.ConvergeFrames;

        // Mean standard deviation over time of the display value, over the upper two thirds of the image (the sky).
        static float Flicker(List<Color[]> frames, int width, int height)
        {
            double sum = 0;
            int count = 0;
            for (int y = height / 3; y < height; y++)
                for (int x = 0; x < width; x++)
                    for (int c = 0; c < 3; c++, count++)
                    {
                        double mean = 0, square = 0;
                        foreach (var f in frames)
                        {
                            float v = Display(f[y * width + x][c]);
                            mean += v;
                            square += v * v;
                        }
                        mean /= frames.Count;
                        sum += System.Math.Sqrt(System.Math.Max(square / frames.Count - mean * mean, 0));
                    }
            return (float)(sum / count);
        }

        static void SaveImage(Color[] image, int width, int height, string path)
        {
            var texture = new Texture2D(width, height, TextureFormat.RGB24, false);
            var pixels = new Color[image.Length];
            for (int i = 0; i < image.Length; i++)
                pixels[i] = new Color(Display(image[i].r), Display(image[i].g), Display(image[i].b));
            texture.SetPixels(pixels);
            texture.Apply();
            System.IO.File.WriteAllBytes(path, texture.EncodeToPNG());
            UnityEngine.Object.DestroyImmediate(texture);
        }

        // The dropdown on the clouds maps to the quality block, and the desktop default is High.
        public static string CloudQualityLevels()
        {
            Require(SkySystem.TryGetBackend(out var b), "ages_sky did not load");
            var desktop = new Ages.Sky.AgesSkyQuality
            {
                size = (uint)sizeof(Ages.Sky.AgesSkyQuality),
                version = AgesSkyH.AGES_SKY_QUALITY_VERSION,
            };
            AgesCore.Check(b.api.quality_preset(b.ctx, (int)SkyQualityPreset.Desktop, &desktop), "quality_preset");
            var high = desktop;
            SkyCloudQualityMap.Apply(SkyCloudQuality.High, ref high);
            Require(high.cloud_rt_mode == desktop.cloud_rt_mode && high.cloud_upsampling_mode == desktop.cloud_upsampling_mode &&
                    high.cloud_view_ray_sample_max_count == desktop.cloud_view_ray_sample_max_count &&
                    high.cloud_shadow_map_ray_sample_max_count == desktop.cloud_shadow_map_ray_sample_max_count &&
                    high.cloud_shadow_map_max_resolution == desktop.cloud_shadow_map_max_resolution,
                    "High differs from the desktop preset");
            var same = desktop;
            SkyCloudQualityMap.Apply(SkyCloudQuality.FromQualitySettings, ref same);
            Require(same.cloud_view_ray_sample_max_count == desktop.cloud_view_ray_sample_max_count, "FromQualitySettings changed values");
            float last = 0f;
            foreach (var level in new[] { SkyCloudQuality.Low, SkyCloudQuality.Medium, SkyCloudQuality.High, SkyCloudQuality.Cinematic })
            {
                var q = desktop;
                SkyCloudQualityMap.Apply(level, ref q);
                Require(q.cloud_view_ray_sample_max_count > last, $"{level} does not trace more than the level below");
                last = q.cloud_view_ray_sample_max_count;
            }
            return "Low < Medium < High (desktop) < Cinematic";
        }

        static bool InspectorShows(Component component, string path)
        {
            var editor = UnityEditor.Editor.CreateEditor(component);
            try
            {
                var root = editor.CreateInspectorGUI();
                return UnityEngine.UIElements.UQueryExtensions.Query<UnityEditor.UIElements.PropertyField>(root).ToList().Exists(f => f.bindingPath == path);
            }
            finally { UnityEngine.Object.DestroyImmediate(editor); }
        }

        // The Cloud quality dropdown and the noise filter are on the clouds inspector, and not on another one.
        public static string CloudInspectorHasQualityControls()
        {
            var go = new GameObject("inspector check");
            try
            {
                var clouds = go.AddComponent<AgesVolumetricClouds>();
                Require(InspectorShows(clouds, "cloudQuality"), "the clouds inspector has no Cloud quality dropdown");
                Require(InspectorShows(clouds, "noiseFilter"), "the clouds inspector has no Noise filter");
                var fog = go.AddComponent<AgesHeightFog>();
                Require(!InspectorShows(fog, "cloudQuality"), "the height fog inspector shows the cloud dropdown");
                return "Cloud quality and Noise filter are on the clouds inspector";
            }
            finally { UnityEngine.Object.DestroyImmediate(go); }
        }

        static string HotSwapNoPop()
        {
            Require(SkySystem.TryGetBackend(out _), "ages_sky did not load: " + SkySystem.Error);
            var detail = new List<string>();
            foreach (bool clouds in new[] { false, true })
            {
                var plain = Sequence(false, clouds);
                var swapped = Sequence(true, clouds);
                var (worst, mean) = Difference(plain, swapped);
                float limit = clouds ? 2f : 1f;
                detail.Add($"{(clouds ? "with clouds" : "clear")}: worst {worst * 255f:F2}/255 (limit {limit}), mean {mean * 255f:F3}/255");
                Require(worst < limit / 255f, string.Join("; ", detail));
            }
            return string.Join("; ", detail);
        }

        // Sixteen settled frames, optionally swapping the library before the last two.
        static Color[] Sequence(bool swap, bool clouds)
        {
            using var rig = new SkyRenderRig();
            var demo = rig.BuildDemo();
            if (clouds) demo.AddClouds();
            var target = SkyRenderRig.HdrTarget(Width, Height);
            try
            {
                for (int i = 0; i < 18; i++)
                {
                    if (swap && i == 16)
                    {
                        var record = HotSwap.Swap(SkySystem.Name);
                        Require(record != null && record.Succeeded, "the swap failed");
                    }
                    SkyRenderRig.Render(demo, target, 1.0 + i / 30.0);
                }
                return SkyRenderRig.Read(target);
            }
            finally
            {
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }

        static string UnitsInvariance()
        {
            using var rig = new SkyRenderRig();
            var results = new List<string>();
            bool ok = true;
            using var host = new CentimetreBackend();
            // The full scene, then the sky alone: the second tells a sky difference from a scene one.
            foreach (bool geometry in new[] { true, false })
            {
                string name = geometry ? "scene" : "sky_only";
                var demo = rig.BuildDemo();
                if (!geometry) demo.HideGeometry();
                // URP's shadow map edges move with the scene's units; they are not the sky's.
                demo.sun.shadows = LightShadows.None;
                var a = SkyRenderRig.Capture(demo, Width, Height, 12);
                var constantsA = demo.environment.GetView(demo.camera, AgesSkyH.AGES_SKY_VIEW_MAIN).Constants[0];
                demo.environment.Release();
                demo.Destroy();

                var big = rig.BuildDemo(100f);
                if (!geometry) big.HideGeometry();
                big.sun.shadows = LightShadows.None;
                rig.SetScale(100f); // URP's own distances are in scene units too
                big.environment.BackendOverride = host.Backend;
                try
                {
                    var b = SkyRenderRig.Capture(big, Width, Height, 12);
                    var constantsB = big.environment.GetView(big.camera, AgesSkyH.AGES_SKY_VIEW_MAIN).Constants[0];
                    var (worst, mean) = Difference(a, b);
                    SavePng(a, $"units_{name}_metres");
                    SavePng(b, $"units_{name}_centimetres");
                    string detail = $"{name}: worst {worst * 255f:F2}/255, mean {mean * 255f:F3}/255, " +
                                    $"sky/ground means {Mean(a, Width, Height, 0.8f, 1f):F3}/{Mean(a, Width, Height, 0f, 0.2f):F3} (m) " +
                                    $"{Mean(b, Width, Height, 0.8f, 1f):F3}/{Mean(b, Width, Height, 0f, 0.2f):F3} (cm)";
                    results.Add(detail);
                    if (worst > 1f / 255f)
                    {
                        ok = false;
                        Debug.Log($"[ages:sky] {name}: constants that differ (meters | centimetres)\n" + ConstantDifferences(constantsA, constantsB));
                    }
                }
                finally
                {
                    big.environment.Release();
                    big.Destroy();
                    rig.SetScale(1f);
                }
            }
            string all = "1 unit = 1 m vs 1 cm; " + string.Join("; ", results);
            Require(ok, all);
            return all;
        }

        // Names and values of the shader constants that are not equal in two views.
        static string ConstantDifferences(AgesSkyGpuConstants a, AgesSkyGpuConstants b)
        {
            var pa = (float*)&a;
            var pb = (float*)&b;
            var text = new System.Text.StringBuilder();
            int offset = 0;
            foreach (var (name, floats) in FlatConstants())
            {
                for (int i = 0; i < floats; i++)
                {
                    float x = pa[offset + i], y = pb[offset + i];
                    if (Mathf.Abs(x - y) > 1e-4f * Mathf.Max(1f, Mathf.Max(Mathf.Abs(x), Mathf.Abs(y))))
                        text.AppendLine($"  {name}[{i}] {x:G6} | {y:G6}");
                }
                offset += floats;
            }
            return text.ToString();
        }
    }
}
