// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using Ages.Ephem;
using Ages.Sky.Editor;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using SkyLight = Ages.Sky.Components.AgesSkyLight;

namespace Ages.Samples.Ephem
{
    /// <summary>
    /// Approval demo: three nights and days at 55 degrees north, driven by the
    /// ephemeris, with a burned-in readout written as an ASS file for ffmpeg.
    ///   -executeMethod Ages.Samples.Ephem.EphemDemo.Run -outDir DIR -mode stills|look|video  (no -quit)
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // constant tables only
    public static unsafe class EphemDemo
    {
        const int Width = 1920, Height = 1080, Fps = 30;
        const double Latitude = 55;
        const float DomeRadius = 700;
        // The night is lit this many times brighter than a real full moon, so it can be seen.
        const float MoonBoost = 14;

        struct Segment
        {
            public string title;
            public int year, month, day;
            public float from, to, seconds; // hours; "to" may pass 24
        }

        static readonly Segment[] Segments =
        {
            new Segment { title = "Winter solstice", year = 2026, month = 12, day = 21, from = 7, to = 17, seconds = 12 },
            new Segment { title = "Summer solstice", year = 2026, month = 6, day = 21, from = 3, to = 21, seconds = 14 },
            new Segment { title = "Full moon night", year = 2026, month = 9, day = 26, from = 18, to = 30, seconds = 10 },
        };

        // Name, right ascension and declination (J2000, degrees), magnitude, B-V.
        static readonly (string name, float ra, float dec, float mag, float bv)[] Stars =
        {
            ("Vega", 279.23f, 38.78f, 0.03f, 0.0f), ("Altair", 297.70f, 8.87f, 0.77f, 0.22f),
            ("Deneb", 310.36f, 45.28f, 1.25f, 0.09f), ("Fomalhaut", 344.41f, -29.62f, 1.16f, 0.09f),
            ("Aldebaran", 68.98f, 16.51f, 0.85f, 1.54f), ("Capella", 79.17f, 46.00f, 0.08f, 0.80f),
            ("Betelgeuse", 88.79f, 7.41f, 0.50f, 1.85f), ("Rigel", 78.63f, -8.20f, 0.13f, -0.03f),
            ("", 56.87f, 24.11f, 2.87f, -0.09f), ("", 47.04f, 40.96f, 2.10f, -0.05f), ("", 51.08f, 49.86f, 1.80f, 0.48f),
            ("", 2.10f, 29.09f, 2.06f, -0.11f), ("", 345.94f, 28.08f, 2.40f, 1.67f), ("", 346.19f, 15.21f, 2.50f, -0.04f),
            ("", 3.31f, 15.18f, 2.80f, -0.23f), ("", 17.43f, 35.62f, 2.05f, 1.58f), ("", 30.97f, 42.33f, 2.10f, 1.37f),
            ("", 31.79f, 23.46f, 2.00f, 1.15f), ("", 10.90f, -17.99f, 2.00f, 1.02f), ("", 326.05f, 9.88f, 2.40f, 1.52f),
            ("", 263.73f, 12.56f, 2.10f, 0.15f), ("", 81.28f, 6.35f, 1.64f, -0.22f), ("", 84.05f, -1.20f, 1.69f, -0.19f),
            ("", 85.19f, -1.94f, 1.77f, -0.20f), ("", 83.00f, -0.30f, 2.23f, -0.22f), ("", 86.94f, -9.67f, 2.10f, -0.18f),
            ("", 81.57f, 28.61f, 1.65f, -0.13f),
        };

        static readonly (int body, string name, Color color)[] Planets =
        {
            (AgesEphemH.AGES_EPHEM_BODY_MARS, "Mars", new Color(1f, 0.45f, 0.25f)),
            (AgesEphemH.AGES_EPHEM_BODY_JUPITER, "Jupiter", new Color(1f, 0.9f, 0.7f)),
            (AgesEphemH.AGES_EPHEM_BODY_SATURN, "Saturn", new Color(0.95f, 0.85f, 0.55f)),
        };

        sealed class Scene
        {
            public SkyDemoScene demo;
            public AgesEphemWorld world;
            public AgesDayProfile profile;
            public SkyLight moonSky;
            public Transform moon;
            public Material dotMaterial, moonMaterial;
            public readonly List<Transform> stars = new List<Transform>(), planets = new List<Transform>();
            public readonly List<Material> starMaterials = new List<Material>(), planetMaterials = new List<Material>();
            public readonly List<GameObject> dots = new List<GameObject>();
            // Whole hours on the current sun path: hour and direction.
            public readonly List<(int hour, Vector3 dir)> path = new List<(int, Vector3)>();
            public int segment = -1;
            public AgesEphemEvents events;
        }

        public static void Run()
        {
            int failed = 0;
            try
            {
                string dir = Arg("-outDir") ?? throw new ArgumentException("-outDir <dir> is required");
                string mode = Arg("-mode") ?? "stills";
                bool stills = mode != "video";
                if (mode == "stills")
                {
                    failed += Ages.Ephem.Editor.AgesEphemValidation.Check();
                    var layout = Ages.EditorTools.BindingLayoutCheck.Check();
                    bool bound = layout.Problems.Count == 0 && layout.Structs > 0;
                    if (!bound) failed++;
                    Debug.Log($"AGES-{(bound ? "PASS" : "FAIL")} ephem bindings-layout | {layout.Headers} headers, " +
                              $"{layout.Structs} structs, {layout.Fields} fields {string.Join(" / ", layout.Problems)}");
                }
                Render(dir, stills);
                Debug.Log($"AGES-PASS ephem demo frames in {dir}");
                if (mode != "stills")
                {
                    EditorApplication.Exit(failed == 0 ? 0 : 1);
                    return;
                }
                // Leave a scene with a world open for the window screenshots, which end the editor.
                bool built = EditorApplication.ExecuteMenuItem("Tools/AGES/Ephem/Build Sample Scene");
                Debug.Log($"AGES-{(built ? "PASS" : "FAIL")} ephem sample-scene");
                Debug.Log($"AGES-INFO ephem checks done, {failed + (built ? 0 : 1)} failed");
                Ages.EditorKit.AgesWindowCapture.CaptureDocs();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Debug.Log("AGES-FAIL ephem demo");
                EditorApplication.Exit(1);
            }
        }

        static string Arg(string name)
        {
            var args = Environment.GetCommandLineArgs();
            int at = Array.IndexOf(args, name);
            return at >= 0 && at + 1 < args.Length ? args[at + 1] : null;
        }

        static void Render(string dir, bool stills)
        {
            Directory.CreateDirectory(dir);
            ShaderUtil.allowAsyncCompilation = false;
            var timeline = new List<(int segment, float hour)>();
            for (int s = 0; s < Segments.Length; s++)
            {
                Segment seg = Segments[s];
                int n = Mathf.RoundToInt(seg.seconds * Fps);
                for (int i = 0; i < n; i++) timeline.Add((s, Mathf.Lerp(seg.from, seg.to, i / (float)(n - 1))));
            }
            if (stills)
            {
                var picked = new List<(int, float)>
                    { (0, 8.6f), (0, 12f), (1, 6f), (1, 12f), (1, 19.5f), (2, 24f) };
                timeline = picked;
            }

            using var rig = new SkyRenderRig();
            ConfigureShadows(rig.Asset);
            EnablePostProcessing(rig.Asset);
            var scene = Build(rig);
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            target.Create();
            var image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            var ass = new Ass();
            try
            {
                for (int f = 0; f < timeline.Count; f++)
                {
                    var (segment, hour) = timeline[f];
                    bool jump = stills || segment != scene.segment;
                    Pose(scene, segment, hour);
                    // The sky's probes and exposure of one frame light the next.
                    for (int i = 0; jump && i < 6; i++) SkyRenderRig.Render(scene.demo, target, 1 + i / (double)Fps);
                    SkyRenderRig.Render(scene.demo, target, 2 + f / (double)Fps);
                    var active = RenderTexture.active;
                    RenderTexture.active = target;
                    image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                    RenderTexture.active = active;
                    File.WriteAllBytes(Path.Combine(dir, $"raw_{f:D5}.png"), image.EncodeToPNG());
                    Readout(ass, f, scene, segment, hour);
                }
                ass.Save(Path.Combine(dir, "hud.ass"));
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(image);
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }

        static void ConfigureShadows(UniversalRenderPipelineAsset asset)
        {
            var s = new SerializedObject(asset);
            s.FindProperty("m_MainLightShadowsSupported").boolValue = true;
            s.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            s.FindProperty("m_ShadowCascadeCount").intValue = 4;
            s.FindProperty("m_Cascade4Split").vector3Value = new Vector3(0.12f, 0.27f, 0.52f);
            s.FindProperty("m_ShadowDistance").floatValue = 160;
            s.FindProperty("m_SoftShadowsSupported").boolValue = true;
            s.FindProperty("m_SoftShadowQuality").intValue = (int)SoftShadowQuality.High;
            s.ApplyModifiedPropertiesWithoutUndo();
        }

        // The project's renderer carries no post-process data, which silently turns off
        // exposure, tonemapping and SMAA. The rig's copy is temporary, so set URP's own.
        static void EnablePostProcessing(UniversalRenderPipelineAsset asset)
        {
            var list = new SerializedObject(asset).FindProperty("m_RendererDataList");
            var renderer = (UniversalRendererData)list.GetArrayElementAtIndex(0).objectReferenceValue;
            renderer.postProcessData = AssetDatabase.LoadAssetAtPath<PostProcessData>(
                "Packages/com.unity.render-pipelines.universal/Runtime/Data/PostProcessData.asset");
            if (renderer.postProcessData == null) throw new InvalidOperationException("URP post-process data not found");
            renderer.SetDirty();
        }

        static Scene Build(SkyRenderRig rig)
        {
            var scene = new Scene { demo = rig.BuildDemo() };
            var demo = scene.demo;
            // The sky demo's distant boxes and fog volume are not part of this scene.
            foreach (Transform child in demo.root.transform)
                if (child.name.StartsWith("Box") || child.name == "Local Fog Volume") child.gameObject.SetActive(false);

            Solid(PrimitiveType.Cube, "Obelisk", new Vector3(0, 4, 0), new Vector3(1.2f, 8, 1.2f), rig.Box);
            for (int i = 0; i < 12; i++)
            {
                float a = i * 30 * Mathf.Deg2Rad;
                Solid(PrimitiveType.Cylinder, "Post", new Vector3(Mathf.Sin(a) * 11, 1.25f, Mathf.Cos(a) * 11),
                      new Vector3(0.45f, 1.25f, 0.45f), rig.Box);
            }
            Solid(PrimitiveType.Sphere, "Ball", new Vector3(-17, 2, -6), Vector3.one * 4, rig.Box);
            Solid(PrimitiveType.Cube, "Block", new Vector3(17, 1.5f, -4), new Vector3(5, 3, 3), rig.Box);

            var camera = demo.camera;
            camera.tag = "MainCamera";
            camera.transform.SetPositionAndRotation(new Vector3(0, 10, 34), Quaternion.Euler(-19, 180, 0));
            camera.fieldOfView = 84;
            camera.aspect = Width / (float)Height;
            var data = camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;

            var volume = ScriptableObject.CreateInstance<VolumeProfile>();
            volume.Add<Tonemapping>(true).mode.Override(TonemappingMode.Neutral);
            demo.root.AddComponent<Volume>().sharedProfile = volume;

            scene.profile = ScriptableObject.CreateInstance<AgesDayProfile>();
            scene.profile.latitudeDeg = Latitude;
            scene.profile.run = false;

            var moonObject = new GameObject("Moon Light");
            moonObject.transform.SetParent(demo.root.transform, false);
            var moonLight = moonObject.AddComponent<Light>();
            moonLight.type = LightType.Directional;
            moonLight.shadows = LightShadows.Soft;
            scene.moonSky = moonObject.AddComponent<SkyLight>();
            scene.moonSky.index = 1;
            scene.moonSky.EnsureDefaults();
            demo.sun.shadows = LightShadows.Soft;

            scene.world = new GameObject("Day Cycle").AddComponent<AgesEphemWorld>();
            scene.world.profile = scene.profile;
            scene.world.sunLight = demo.sun;
            scene.world.moonLight = moonLight;
            scene.world.driveSunIntensity = false; // the sky light sets it
            scene.world.driveMoonIntensity = false;

            var unlit = Shader.Find("Universal Render Pipeline/Unlit");
            scene.dotMaterial = new Material(unlit);
            scene.moonMaterial = new Material(unlit);
            scene.moon = Marker("Moon marker", scene.moonMaterial);
            foreach (var star in Stars)
            {
                var m = new Material(unlit);
                scene.starMaterials.Add(m);
                scene.stars.Add(Marker("Star", m));
            }
            foreach (var planet in Planets)
            {
                var m = new Material(unlit);
                scene.planetMaterials.Add(m);
                scene.planets.Add(Marker(planet.name, m));
            }
            return scene;
        }

        static void Solid(PrimitiveType type, string name, Vector3 at, Vector3 size, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.position = at;
            go.transform.localScale = size;
            go.GetComponent<MeshRenderer>().sharedMaterial = material;
        }

        static Transform Marker(string name, Material material)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            go.name = name;
            var r = go.GetComponent<MeshRenderer>();
            r.sharedMaterial = material;
            r.shadowCastingMode = ShadowCastingMode.Off;
            r.receiveShadows = false;
            return go.transform;
        }

        static void SetClock(Scene scene, int segment, float hour)
        {
            Segment s = Segments[segment];
            var date = new DateTime(s.year, s.month, s.day).AddDays(Mathf.FloorToInt(hour / 24));
            scene.world.previewHour = Mathf.Repeat(hour, 24);
            scene.world.Tick(0);
            scene.world.SetDate(date.Year, date.Month, date.Day);
            scene.world.Tick(0);
        }

        // The sun's path (the moon's in the night segment) as dots in the sky, from the ephemeris.
        static void BuildPath(Scene scene, int segment)
        {
            foreach (var d in scene.dots) UnityEngine.Object.DestroyImmediate(d);
            scene.dots.Clear();
            scene.path.Clear();
            for (int step = 0; step < 24 * 3; step++)
            {
                float at = (IsNight(segment) ? Segments[segment].from : 0) + step / 3f;
                SetClock(scene, segment, at);
                Vector3 dir = IsNight(segment) ? scene.world.MoonDirection : scene.world.SunDirection;
                if (dir.y < 0) continue;
                var dot = Marker("Path", scene.dotMaterial);
                dot.position = scene.demo.camera.transform.position + dir * DomeRadius;
                dot.localScale = Vector3.one * (step % 3 == 0 ? 8f : 4.5f);
                scene.dots.Add(dot.gameObject);
                if (step % 3 == 0) scene.path.Add(((int)at % 24, dir));
            }
        }

        static bool IsNight(int segment) => Segments[segment].to > 24;

        static void Pose(Scene scene, int segment, float hour)
        {
            if (segment != scene.segment)
            {
                scene.segment = segment;
                BuildPath(scene, segment);
                Segment s = Segments[segment];
                if (!EphemSystem.TrySunEvents(scene.profile, s.year, s.month, s.day, out scene.events))
                    throw new InvalidOperationException("sun_events failed");
            }
            SetClock(scene, segment, hour);
            var frame = scene.world.Frame;
            Vector3 eye = scene.demo.camera.transform.position;

            float elevation = (float)frame.sun.elevation_refracted_rad * Mathf.Rad2Deg;
            float night = Mathf.SmoothStep(0, 1, Mathf.InverseLerp(0, -12, elevation));

            float lux = 0.05f * Mathf.Lerp(1, MoonBoost, night) * frame.moon_light_scale;
            scene.moonSky.settings.illuminanceLux = lux;
            scene.moonSky.MarkDirty();

            scene.dotMaterial.SetColor("_BaseColor", (IsNight(segment) ? new Color(0.45f, 0.6f, 1f) : new Color(1f, 0.75f, 0.2f)) * 1.1f);
            Vector3 moon = scene.world.MoonDirection;
            scene.moon.position = eye + moon * DomeRadius;
            // Three times the real angular size, so it reads at video resolution.
            scene.moon.localScale = Vector3.one * (6 * DomeRadius * Mathf.Tan(frame.moon.angular_radius_rad));
            scene.moon.gameObject.SetActive(moon.y > 0);
            scene.moonMaterial.SetColor("_BaseColor", new Color(0.85f, 0.87f, 0.95f));

            var h = EphemSystem.Handle;
            var input = new AgesEphemStarIn[Stars.Length];
            var output = new AgesEphemStarOut[Stars.Length];
            for (int i = 0; i < Stars.Length; i++)
                input[i] = new AgesEphemStarIn
                {
                    ra_rad = Stars[i].ra * Mathf.Deg2Rad, dec_rad = Stars[i].dec * Mathf.Deg2Rad,
                    magnitude = Stars[i].mag, color_bv = Stars[i].bv,
                };
            fixed (AgesEphemStarIn* i = input)
            fixed (AgesEphemStarOut* o = output)
                AgesCore.Check(h.Api.stars_transform(h.Context, frame.julian_date_utc, i, o, 0, (uint)input.Length),
                               "ephem stars_transform");
            float starLight = Mathf.InverseLerp(-4, -10, elevation);
            for (int i = 0; i < Stars.Length; i++)
            {
                Vector3 dir = StarDirection(frame, output[i]);
                scene.stars[i].position = eye + dir * DomeRadius;
                scene.stars[i].localScale = Vector3.one * Mathf.Lerp(5.5f, 2.5f, Mathf.InverseLerp(0, 3, Stars[i].mag));
                scene.stars[i].gameObject.SetActive(dir.y > 0 && starLight > 0);
                var c = new Color(output[i].r, output[i].g, output[i].b);
                scene.starMaterials[i].SetColor("_BaseColor", c / Mathf.Max(c.maxColorComponent, 1e-3f) * starLight);
            }

            var observer = new AgesEphemObserver
            {
                size = (uint)sizeof(AgesEphemObserver), version = 1, latitude_rad = Latitude * Math.PI / 180,
            };
            for (int i = 0; i < Planets.Length; i++)
            {
                int body = Planets[i].body;
                AgesEphemBodyState state = default;
                AgesCore.Check(h.Api.bodies_at(h.Context, frame.julian_date_utc, &observer, &body, 1, &state), "ephem bodies_at");
                Vector3 dir = AgesEphemWorld.ToVector3(state.direction);
                scene.planets[i].position = eye + dir * DomeRadius;
                scene.planets[i].localScale = Vector3.one * 5f;
                scene.planets[i].gameObject.SetActive(dir.y > 0 && starLight > 0);
                scene.planetMaterials[i].SetColor("_BaseColor", Planets[i].color * starLight);
            }
        }

        static Vector3 StarDirection(in AgesEphemFrame frame, in AgesEphemStarOut star) =>
            (AgesEphemWorld.ToVector3(frame.star_x) * star.dir.x + AgesEphemWorld.ToVector3(frame.star_y) * star.dir.y +
             AgesEphemWorld.ToVector3(frame.star_z) * star.dir.z).normalized;

        static string Clock(double hours)
        {
            int minutes = (int)Math.Round(hours * 60) % (24 * 60);
            return $"{minutes / 60:00}:{minutes % 60:00}";
        }

        static void Readout(Ass ass, int frameIndex, Scene scene, int segment, float hour)
        {
            ass.Begin(frameIndex);
            var f = scene.world.Frame;
            var camera = scene.demo.camera;
            Vector3 eye = camera.transform.position;
            Segment s = Segments[segment];
            double deg = 180 / Math.PI;

            ass.Box(24, 24, 670, 308);
            ass.Text(44, 276, 28, IsNight(segment) ? "Dots: the moon's path tonight" : "Dots: the sun's path today");
            ass.Text(44, 36, 44, FormattableString.Invariant($"{s.title}  {Latitude:0}° N 0° E"));
            ass.Text(44, 92, 56, FormattableString.Invariant(
                $"{f.local_date.year}-{f.local_date.month:00}-{f.local_date.day:00}   {Clock(f.time_hours)} UTC"));
            ass.Text(44, 162, 32, FormattableString.Invariant(
                $"Sun   azimuth {f.sun.azimuth_rad * deg:0.0}°   elevation {f.sun.elevation_refracted_rad * deg:0.0}°"));
            ass.Text(44, 200, 32, FormattableString.Invariant(
                $"Moon  azimuth {f.moon.azimuth_rad * deg:0.0}°   elevation {f.moon.elevation_refracted_rad * deg:0.0}°   {f.moon.illuminated_fraction * 100:0}% lit"));
            ass.Text(44, 238, 32, $"Sunrise {Clock(scene.events.sunrise_hours)}   noon {Clock(scene.events.solar_noon_hours)}   sunset {Clock(scene.events.sunset_hours)}");

            // Labels that follow things in the picture.
            void Label(Vector3 world, string text, int size, float dy)
            {
                Vector3 p = camera.WorldToViewportPoint(world);
                if (p.z <= 0 || p.x < 0.02f || p.x > 0.98f || p.y < 0.02f || p.y > 0.98f) return;
                float x = p.x * Width, y = (1 - p.y) * Height + dy;
                if (x < 710 && y < 350) return;
                if (x > 1510 && y < 400) return; // the sky chart
                // Hour labels give way to the moon's own label.
                if (text.EndsWith("h") && scene.moon.gameObject.activeSelf &&
                    Vector3.Angle(world - eye, scene.moon.position - eye) < 5) return;
                ass.Centered(x, y, size, text);
            }
            foreach (var (h, dir) in scene.path)
                if (h % 2 == 0) Label(eye + dir * DomeRadius, $"{h:00}h", 24, 22);
            foreach (var (az, name) in new[] { (90, "E"), (135, "SE"), (180, "S"), (225, "SW"), (270, "W") })
                Label(eye + new Vector3(Mathf.Sin(az * Mathf.Deg2Rad), 0.012f, Mathf.Cos(az * Mathf.Deg2Rad)) * DomeRadius, name, 40, 0);
            for (int i = 0; i < Stars.Length; i++)
                if (Stars[i].name.Length > 0 && scene.stars[i].gameObject.activeSelf)
                    Label(scene.stars[i].position, Stars[i].name, 22, 20);
            for (int i = 0; i < Planets.Length; i++)
                if (scene.planets[i].gameObject.activeSelf) Label(scene.planets[i].position, Planets[i].name, 24, 22);
            if (scene.moon.gameObject.activeSelf) Label(scene.moon.position, "Moon (drawn 3x)", 24, 30);

            // Sky chart seen from above: centre is straight up, the ring is the horizon.
            const float cx = 1720, cy = 200, radius = 150;
            ass.Disc(cx, cy, radius + 30, "000000", 0x70);
            ass.Disc(cx, cy, radius, "804020", 0x60);
            ass.Centered(cx, cy - radius - 15, 26, "N");
            ass.Centered(cx + radius + 15, cy, 26, "E");
            ass.Centered(cx, cy + radius + 15, 26, "S");
            ass.Centered(cx - radius - 15, cy, 26, "W");
            Vector2 Chart(Vector3 d)
            {
                float zenith = Mathf.Acos(Mathf.Clamp(d.y, -1, 1)) / (Mathf.PI / 2);
                Vector2 flat = new Vector2(d.x, -d.z).normalized;
                return new Vector2(cx, cy) + flat * (zenith * radius);
            }
            foreach (var d in scene.dots)
            {
                Vector2 p = Chart((d.transform.position - eye).normalized);
                ass.Disc(p.x, p.y, 2.5f, IsNight(segment) ? "FFA080" : "30C0FF", 0);
            }
            if (scene.world.MoonDirection.y > 0)
            {
                Vector2 p = Chart(scene.world.MoonDirection);
                ass.Disc(p.x, p.y, 9, "F0E0E0", 0);
            }
            if (scene.world.SunDirection.y > 0)
            {
                Vector2 p = Chart(scene.world.SunDirection);
                ass.Disc(p.x, p.y, 12, "00E0FF", 0);
            }
        }

        // A minimal ASS writer: one set of events per video frame. Colours are BGR.
        sealed class Ass
        {
            readonly StringBuilder _events = new StringBuilder();
            string _times;

            public void Begin(int frame) => _times = $"{Time(frame)},{Time(frame + 1)}";

            // Centiseconds that fall between frame timestamps, so each frame matches one set.
            static string Time(int frame)
            {
                int cs = Math.Max(0, (int)Math.Round((frame - 0.5) * 100.0 / Fps));
                return $"{cs / 360000}:{cs / 6000 % 60:00}:{cs / 100 % 60:00}.{cs % 100:00}";
            }

            void Event(int layer, string text) =>
                _events.Append("Dialogue: ").Append(layer).Append(',').Append(_times).Append(",Hud,,0,0,0,,").Append(text).Append('\n');

            static string N(float v) => v.ToString("0.#", CultureInfo.InvariantCulture);

            public void Text(float x, float y, int size, string text) => Event(2, $"{{\\an7\\pos({N(x)},{N(y)})\\fs{size}}}{text}");

            public void Centered(float x, float y, int size, string text) => Event(2, $"{{\\an5\\pos({N(x)},{N(y)})\\fs{size}}}{text}");

            public void Box(float x, float y, float w, float h) =>
                Event(0, $"{{\\an7\\pos(0,0)\\bord0\\shad0\\1c&H000000&\\1a&H70&\\p1}}m {N(x)} {N(y)} l {N(x + w)} {N(y)} {N(x + w)} {N(y + h)} {N(x)} {N(y + h)}");

            public void Disc(float x, float y, float r, string bgr, int alpha)
            {
                float k = r * 0.5523f;
                Event(1, $"{{\\an7\\pos(0,0)\\bord0\\shad0\\1c&H{bgr}&\\1a&H{alpha:X2}&\\p1}}m {N(x - r)} {N(y)} " +
                         $"b {N(x - r)} {N(y - k)} {N(x - k)} {N(y - r)} {N(x)} {N(y - r)} " +
                         $"b {N(x + k)} {N(y - r)} {N(x + r)} {N(y - k)} {N(x + r)} {N(y)} " +
                         $"b {N(x + r)} {N(y + k)} {N(x + k)} {N(y + r)} {N(x)} {N(y + r)} " +
                         $"b {N(x - k)} {N(y + r)} {N(x - r)} {N(y + k)} {N(x - r)} {N(y)}");
            }

            public void Save(string path) => File.WriteAllText(path,
                "[Script Info]\nScriptType: v4.00+\nPlayResX: 1920\nPlayResY: 1080\n\n" +
                "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, " +
                "Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n" +
                "Style: Hud,Liberation Sans,32,&H00FFFFFF,&H00FFFFFF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,7,0,0,0,1\n\n" +
                "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n" + _events);
        }
    }
}
