// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// -executeMethod Ages.ScreenSpace.Editor.AgesScreenSpaceDemo.RunAll
// One run: the validator checks, the review stills and the video frames.
// -agesStills <folder> -agesFrames <folder>
using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.ScreenSpace.Editor
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesScreenSpaceDemo
    {
        const int Fps = 30, Settle = 12;
        static int s_Failures, s_Errors;

        static string Argument(string name, string fallback)
        {
            var args = Environment.GetCommandLineArgs();
            int i = Array.IndexOf(args, name);
            return i >= 0 && i + 1 < args.Length ? args[i + 1] : fallback;
        }

        static void Check(string name, bool ok, string detail)
        {
            if (!ok) s_Failures++;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} sslight.{name}: {detail}");
        }

        static void CountErrors(string message, string trace, LogType type)
        {
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) s_Errors++;
        }

        public static void RunAll()
        {
            s_Failures = s_Errors = 0;
            UnityEditor.ShaderUtil.allowAsyncCompilation = false;
            Application.logMessageReceived += CountErrors;
            try
            {
                using var scene = new AgesScreenSpaceDemoScene();
                Validate(scene);
                Stills(scene, Argument("-agesStills", "native/out/video/sslight-stills"));
                Frames(scene, Argument("-agesFrames", "native/out/video/sslight"));
            }
            catch (Exception e)
            {
                Check("run", false, e.ToString());
            }
            Application.logMessageReceived -= CountErrors;
            Check("noErrors", s_Errors == 0, $"{s_Errors} errors logged during the run");
            Debug.Log($"AGES-SUMMARY sslight: {s_Failures} failed");
            if (Application.isBatchMode) EditorApplication.Exit(s_Failures == 0 ? 0 : 1);
        }

        // ---- validator --------------------------------------------------------

        static Color[] Read(RenderTexture source)
        {
            var request = AsyncGPUReadback.Request(source, 0, TextureFormat.RGBAFloat);
            request.WaitForCompletion();
            if (request.hasError) throw new InvalidOperationException("readback failed: " + source.name);
            return request.GetData<Color>().ToArray();
        }

        static float Share(Color[] pixels, Func<Color, bool> test)
        {
            int n = 0;
            foreach (var p in pixels)
                if (test(p)) n++;
            return n / (float)pixels.Length;
        }

        static bool Finite(Color[] pixels) =>
            Share(pixels, p => float.IsNaN(p.r + p.g + p.b) || float.IsInfinity(p.r + p.g + p.b)) == 0f;

        static Color32[] Settled(AgesScreenSpaceDemoScene s)
        {
            for (int i = 0; i < Settle; i++) s.Render();
            return s.Render().GetPixels32();
        }

        static float Changed(Color32[] a, Color32[] b)
        {
            int n = 0;
            for (int i = 0; i < a.Length; i++)
                if (Mathf.Abs(a[i].r - b[i].r) + Mathf.Abs(a[i].g - b[i].g) + Mathf.Abs(a[i].b - b[i].b) > 6) n++;
            return n / (float)a.Length;
        }

        static void Validate(AgesScreenSpaceDemoScene s)
        {
            s.Look(new Vector3(0f, 2.4f, -5.2f), new Vector3(0f, 0.35f, 0.4f));
            s.Effects(false, false, false, false);
            var off = Settled(s);
            Check("sceneRenders", Share(Array.ConvertAll(off, c => (Color)c), c => c.r > 0.99f && c.b > 0.99f && c.g < 0.01f) < 0.001f
                                  && Share(Array.ConvertAll(off, c => (Color)c), c => c.grayscale > 0.08f) > 0.3f, "lit, no missing-shader magenta");

            s.Effects(true, false, false, false);
            float aoChange = Changed(off, Settled(s));
            var view = s.feature.View(s.camera);
            Check("passesRun", view != null && view.output.passes != 0, view == null ? "no view" : $"passes 0x{view.output.passes:x}");
            var ao = Read(view.aoResult);
            float open = Share(ao, p => p.r > 0.95f), dark = Share(ao, p => p.r < 0.7f);
            Check("aoOpenFloorAndCorners", Finite(ao) && open > 0.4f && dark > 0.003f && dark < 0.3f,
                  $"unoccluded {open:P1}, occluded below 0.7 {dark:P2}, image changed {aoChange:P1}");
            Check("aoChangesImage", aoChange > 0.01f, $"{aoChange:P1}");

            s.Effects(false, true, false, false);
            float contactChange = Changed(off, Settled(s));
            view = s.feature.View(s.camera);
            var contact = Read(view.shadowContact);
            var screen = Read(view.shadowScreen);
            var normals = Read(view.normalRoughness);
            // Surface pixels only: behind the sky the contact buffer means nothing.
            int surface = 0, lit = 0, shadowed = 0, carried = 0;
            for (int i = 0; i < normals.Length; i++)
            {
                if (normals[i].r == 0f && normals[i].g == 0f && normals[i].b == 0f) continue;
                surface++;
                if (contact[i].r > 0.95f) lit++;
                if (contact[i].r >= 0.5f) continue;
                shadowed++;
                if (screen[i].r < 0.5f) carried++;
            }
            float litShare = lit / (float)Mathf.Max(surface, 1), shadowedShare = shadowed / (float)Mathf.Max(surface, 1);
            Check("contactShadows", Finite(contact) && litShare > 0.6f && shadowedShare > 0.002f,
                  $"of surface pixels: lit {litShare:P1}, shadowed {shadowedShare:P2}; image changed {contactChange:P2}");
            Check("sunShadowResolve", shadowed > 0 && carried > shadowed * 0.99f && Share(screen, p => p.r > 0.95f) > 0.4f,
                  $"{carried} of {shadowed} contact-shadowed pixels are dark in the sun shadow map");

            s.Effects(false, false, true, false);
            float ssrChange = Changed(off, Settled(s));
            view = s.feature.View(s.camera);
            var ssr = Read(view.ssrTrace);
            float hits = Share(ssr, p => p.a > 0.5f);
            Check("reflectionsHit", Finite(ssr) && hits > 0.02f, $"rays with a hit {hits:P1}, image changed {ssrChange:P1}");
            Check("reflectionsChangeImage", ssrChange > 0.02f, $"{ssrChange:P1}");

            s.Effects(false, false, false, true);
            float sssChange = Changed(off, Settled(s));
            view = s.feature.View(s.camera);
            Check("subsurfaceRuns", view.sssFiltered != null, view.sssFiltered != null ? "buffers present" : "no profile reached the library");
            if (view.sssFiltered != null)
            {
                var diffuse = Read(view.sssDiffuse);
                var filtered = Read(view.sssFiltered);
                double before = 0, after = 0;
                int n = 0;
                int fw = view.sssFiltered.width, fh = view.sssFiltered.height;
                int dw = view.sssDiffuse.width, dh = view.sssDiffuse.height;
                for (int i = 0; i < filtered.Length; i++)
                {
                    if (filtered[i].a <= 0.5f) continue;
                    var direct = diffuse[(i / fw) * dh / fh * dw + (i % fw) * dw / fw];
                    before += direct.r + direct.g + direct.b;
                    after += (filtered[i].r + filtered[i].g + filtered[i].b) / filtered[i].a;
                    n++;
                }
                double ratio = after / Math.Max(before, 1e-6);
                Check("subsurfaceKeepsEnergy", Finite(filtered) && n > 1000 && ratio > 0.9 && ratio < 1.1,
                      $"{n} pixels, blurred/direct {ratio:F3}, image changed {sssChange:P2}");
            }
            Check("subsurfaceChangesImage", sssChange > 0.0005f, $"{sssChange:P2}");
            s.Effects(true, true, true, true);
            Settled(s);
        }

        // ---- review stills and video ------------------------------------------

        sealed class Shot
        {
            public string name;
            public Vector3 from, to, at;
            public bool ao, contact, reflections, subsurface; // switched on half way
            public float sunPitch = 42f, sunYaw = -35f, sunSweep, sssScale = 1f;
        }

        static readonly Shot[] s_Shots =
        {
            new Shot { name = "ambient-occlusion", from = new Vector3(-1.35f, 1.35f, -1.55f), to = new Vector3(-1.75f, 1.3f, -1.5f),
                       at = new Vector3(-2.65f, 0.35f, 1.25f), ao = true },
            new Shot { name = "contact-shadows", from = new Vector3(-0.5f, 0.8f, -2.75f), to = new Vector3(0.1f, 0.8f, -2.75f),
                       at = new Vector3(-0.05f, 0.02f, -1.4f), contact = true, sunPitch = 32f, sunYaw = -50f, sunSweep = 40f },
            new Shot { name = "reflections", from = new Vector3(-0.9f, 1.15f, -2.7f), to = new Vector3(0.9f, 1.15f, -2.7f),
                       at = new Vector3(0f, 0.2f, 0.9f), reflections = true },
            new Shot { name = "subsurface", from = new Vector3(2.15f, 0.95f, -1.15f), to = new Vector3(2.95f, 0.95f, -1.15f),
                       at = new Vector3(2.55f, 0.72f, 0.6f), subsurface = true, sunPitch = 30f, sunYaw = -65f, sssScale = 3f },
            new Shot { name = "all", from = new Vector3(-1.2f, 2.3f, -5.2f), to = new Vector3(1.2f, 2.3f, -5.2f),
                       at = new Vector3(0f, 0.35f, 0.4f), ao = true, contact = true, reflections = true, subsurface = true, sssScale = 3f },
        };

        const float ShotSeconds = 6f;

        static void Pose(AgesScreenSpaceDemoScene s, Shot shot, float t, bool on)
        {
            s.Look(Vector3.Lerp(shot.from, shot.to, Mathf.SmoothStep(0f, 1f, t)), shot.at);
            s.SetSun(shot.sunPitch, shot.sunYaw + shot.sunSweep * t);
            s.mover.SetPositionAndRotation(new Vector3(Mathf.Sin(t * 5f) * 0.55f, 0.2f, 0.25f),
                                           Quaternion.Euler(0f, t * 140f, 0f));
            s.volume.subsurfaceScale.value = shot.sssScale;
            s.Effects(on && shot.ao, on && shot.contact, on && shot.reflections, on && shot.subsurface);
        }

        static void Save(Texture2D image, string path) => File.WriteAllBytes(path, image.EncodeToPNG());

        static void Stills(AgesScreenSpaceDemoScene s, string folder)
        {
            Directory.CreateDirectory(folder);
            foreach (var shot in s_Shots)
                foreach (bool on in new[] { false, true })
                {
                    if (!on && shot.name == "all") continue;
                    Pose(s, shot, 0.5f, on);
                    for (int i = 0; i < Settle; i++) s.Render();
                    Save(s.Render(), Path.Combine(folder, $"{shot.name}-{(on ? "on" : "off")}.png"));
                }
            Debug.Log($"AGES-PASS sslight.stills: {folder}");
        }

        static void Frames(AgesScreenSpaceDemoScene s, string folder)
        {
            if (Directory.Exists(folder)) Directory.Delete(folder, true);
            Directory.CreateDirectory(folder);
            int frame = 0, perShot = Mathf.RoundToInt(ShotSeconds * Fps);
            foreach (var shot in s_Shots)
            {
                Pose(s, shot, 0f, false);
                for (int i = 0; i < Settle; i++) s.Render();
                for (int i = 0; i < perShot; i++)
                {
                    Pose(s, shot, i / (float)(perShot - 1), i >= perShot / 2);
                    File.WriteAllBytes(Path.Combine(folder, $"frame_{frame++:00000}.jpg"), s.Render().EncodeToJPG(95));
                }
            }
            Debug.Log($"AGES-PASS sslight.video: {frame} frames in {folder}");
        }
    }
}
