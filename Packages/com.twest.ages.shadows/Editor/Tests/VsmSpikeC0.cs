// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Spike C0 (docs/systems/vsm/tracks/C-unity.md): can the VSM result go through
// URP's screen-space main-light shadow path while URP's cascades draw nothing?
//   -executeMethod Ages.Shadows.Editor.Tests.VsmSpikeC0.Run
using System;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows.Editor.Tests
{
    public static class VsmSpikeC0
    {
        const int Size = 512;
        const float Half = 6; // orthographic half size
        public const uint StarveLayer = 1u << 31;

        public static void Run()
        {
            var report = new AgesReport();
            try { Execute(report); }
            catch (Exception e) { Debug.LogException(e); report.Check("spike.c0", false, e.Message); }
            if (Application.isBatchMode) EditorApplication.Exit(report.Failures == 0 ? 0 : 1);
        }

        public static void Execute(AgesReport report)
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var plane = GameObject.CreatePrimitive(PrimitiveType.Plane);
            plane.transform.localScale = Vector3.one * 2;
            // Light at 45 degrees towards +X: a cube at height 2 casts 2 m further in X.
            Cube(new Vector3(2, 2, 0));
            Cube(new Vector3(-4, 2, 0));

            var lightGo = new GameObject("Sun");
            var light = lightGo.AddComponent<Light>();
            light.type = LightType.Directional;
            light.shadows = LightShadows.Hard;
            light.intensity = 1;
            lightGo.transform.rotation = Quaternion.LookRotation(new Vector3(1, -1, 0));
            RenderSettings.sun = light;

            var camGo = new GameObject("Camera");
            var camera = camGo.AddComponent<Camera>();
            camera.orthographic = true;
            camera.orthographicSize = Half;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camGo.transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.Euler(90, 0, 0));

            var target = new RenderTexture(Size, Size, 32, RenderTextureFormat.ARGB32);
            target.Create();
            var spike = ScriptableObject.CreateInstance<AgesShadowsSpikeFeature>();

            // A: plain URP. The cube shadows must be there, or the test proves nothing.
            float[] a, b, c;
            using (new AgesTestPipeline())
                a = Sample(camera, target, "spike_a_urp");

            var data = light.GetUniversalAdditionalLightData();
            data.customShadowLayers = true;
            data.shadowRenderingLayers = StarveLayer;
            // B: cascades starved, no feature: the shadows must be gone.
            using (new AgesTestPipeline())
                b = Sample(camera, target, "spike_b_starved");
            // C: starved + injected pattern: left half shadowed, right half lit.
            AgesShadowsSpikeFeature.Recorded = 0;
            using (new AgesTestPipeline(spike))
                c = Sample(camera, target, "spike_c_pattern");
            int recorded = AgesShadowsSpikeFeature.Recorded;
            // D: the feature must leave no keyword behind for the next camera.
            float[] d;
            using (new AgesTestPipeline())
                d = Sample(camera, target, "spike_d_after");

            // E: the feature's own way: starve only while one camera renders, then give the light back.
            data.customShadowLayers = false;
            lightGo.AddComponent<AgesShadowLight>();
            int mask = light.renderingLayerMask;
            float[] e, f;
            AgesShadowStarve.Hook();
            try
            {
                using (new AgesTestPipeline())
                {
                    AgesShadowStarve.Set(camera, true);
                    e = Sample(camera, target, "spike_e_camera_starved");
                    AgesShadowStarve.Set(camera, false);
                    f = Sample(camera, target, "spike_f_camera_normal");
                }
            }
            finally { AgesShadowStarve.Unhook(); }

            // Samples: [0] right shadow spot, [1] right open, [2] left shadow spot, [3] left open.
            string Fmt(float[] v) => $"[{v[0]:0.00} {v[1]:0.00} {v[2]:0.00} {v[3]:0.00}]";
            report.Check("spike.c0.control", a[0] < a[1] * 0.7f && a[2] < a[3] * 0.7f, $"URP casts the cube shadows {Fmt(a)}");
            report.Check("spike.c0.starved", Mathf.Abs(b[0] - b[1]) < 0.02f && Mathf.Abs(b[2] - b[3]) < 0.02f && b[1] > 0.2f,
                $"no caster reaches URP's cascade map {Fmt(b)}");
            report.Check("spike.c0.inject", recorded > 0 && c[0] > a[1] * 0.9f && c[1] > a[1] * 0.9f && c[2] < a[3] * 0.7f && c[3] < a[3] * 0.7f,
                $"URP Lit samples the injected texture, left shadowed, right lit {Fmt(c)} recorded={recorded}");
            report.Check("spike.c0.starve-camera", Mathf.Abs(e[0] - e[1]) < 0.02f && Mathf.Abs(e[2] - e[3]) < 0.02f && e[1] > 0.2f &&
                         f[0] < f[1] * 0.7f && light.renderingLayerMask == mask,
                $"per-camera starving removes URP's shadows {Fmt(e)}, other cameras keep them {Fmt(f)}, light mask restored");
            report.Check("spike.c0.restore", Mathf.Abs(d[3] - b[3]) < 0.02f && Mathf.Abs(d[2] - b[2]) < 0.02f, $"keywords restored {Fmt(d)}");

            UnityEngine.Object.DestroyImmediate(spike);
            target.Release();
        }

        static void Cube(Vector3 at)
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            cube.transform.position = at;
        }

        static float[] Sample(Camera camera, RenderTexture target, string name)
        {
            for (int i = 0; i < 3; i++) AgesTestRender.Frame(camera, target);
            var tex = AgesTestRender.Read(target);
            AgesTestRender.SavePng(tex, name);
            // Top-down orthographic: screen x = world x, screen y = world z.
            var points = new[] { new Vector2(4, 0), new Vector2(4, 3), new Vector2(-2, 0), new Vector2(-2, 3) };
            var result = new float[points.Length];
            for (int i = 0; i < points.Length; i++)
                result[i] = tex.GetPixel((int)((points[i].x / (2 * Half) + 0.5f) * Size), (int)((points[i].y / (2 * Half) + 0.5f) * Size)).grayscale;
            UnityEngine.Object.DestroyImmediate(tex);
            return result;
        }
    }
}
