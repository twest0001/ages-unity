// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Batch-mode frames for an approval video of moving casters:
//   -executeMethod Ages.Shadows.Tests.Casters.CasterVideo.Record   (graphics on)
// Left: the shadow map depth the mesh casters raster (straight-down light, page
// grid drawn over it). Right: the same scene through a Unity camera.
// Frames go to $AGES_VIDEO_DIR as frame_00000.png ...
using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Tests.Casters
{
    public static class CasterVideo
    {
        const int Width = 1920, Height = 1080, Half = Width / 2, Fps = 30, Seconds = 12;

        public static void Record()
        {
            int code = 0;
            try
            {
                Frames(Environment.GetEnvironmentVariable("AGES_VIDEO_DIR") ?? "Temp/AgesVsmFrames");
                Debug.Log("AGES-PASS video frames");
            }
            catch (Exception e)
            {
                Debug.Log($"AGES-FAIL video frames: {e}");
                code = 1;
            }
            if (Application.isBatchMode)
                EditorApplication.Exit(code);
        }

        internal static void Frames(string directory)
        {
            Directory.CreateDirectory(directory);
            using var scene = new MeshScene();

            var ground = scene.Primitive(PrimitiveType.Plane, new Vector3(0, -0.5f, 0), Vector3.zero, new Vector3(1.6f, 1, 1.6f));
            ground.GetComponent<MeshRenderer>().shadowCastingMode = ShadowCastingMode.Off;
            var cube = scene.Primitive(PrimitiveType.Cube, new Vector3(3.5f, 1.8f, 2.5f), Vector3.zero, new Vector3(2.5f, 0.6f, 1.2f));
            var ball = scene.Primitive(PrimitiveType.Sphere, Vector3.zero, Vector3.zero, Vector3.one * 1.4f);
            var pill = scene.Primitive(PrimitiveType.Capsule, new Vector3(-3.5f, 1.2f, -3f), Vector3.zero, Vector3.one);
            var column = MeshCasterTests.Column(scene, out var bone1);
            column.transform.SetPositionAndRotation(new Vector3(-1.5f, 0.2f, 1.5f), Quaternion.Euler(0, 20f, -35f));
            // The camera renders many times within one editor frame; re-skin for each.
            column.forceMatrixRecalculationPerRender = true;

            var light = new GameObject("sun").AddComponent<Light>();
            light.type = LightType.Directional;
            light.shadows = LightShadows.None;
            light.transform.rotation = Quaternion.Euler(55f, 30f, 0);
            var camera = new GameObject("camera").AddComponent<Camera>();
            camera.transform.position = new Vector3(0, 11f, -13f);
            camera.transform.LookAt(new Vector3(0, 0.5f, 0));
            camera.fieldOfView = 55f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.05f, 0.06f, 0.08f);
            camera.enabled = false;

            var view = TestView.Down(Vector2.zero, 8f, -8f, 8f, SyntheticPages.Mip, SyntheticPages.VsmId);
            using var views = Gpu.Structured(new[] { view.ToRecord() });
            using var bits = Gpu.Structured(new uint[1]);
            using var pages = SyntheticPages.Identity();
            using var pool = new TestPool(SyntheticPages.Size, SyntheticPages.Size, 1);

            var target = new RenderTexture(Half, Height, 24, GraphicsFormat.R8G8B8A8_SRGB);
            var seen = new Texture2D(Half, Height, TextureFormat.RGBA32, false);
            var frame = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            var pixels = new Color32[Width * Height];
            camera.targetTexture = target;
            try
            {
                for (int f = 0; f < Fps * Seconds; f++)
                {
                    float t = (float)f / Fps;
                    cube.transform.rotation = Quaternion.Euler(25f * Mathf.Sin(t * 1.3f), 40f * t, 15f);
                    ball.transform.position = new Vector3(4f * Mathf.Cos(t * 0.8f), 1f + Mathf.Abs(Mathf.Sin(t * 2.2f)) * 2f,
                                                          -3f + 2f * Mathf.Sin(t * 0.8f));
                    pill.transform.rotation = Quaternion.Euler(70f * t, 25f * t, 0);
                    bone1.localRotation = Quaternion.Euler(30f * Mathf.Sin(t * 1.7f), 0, 70f * Mathf.Sin(t * 2.4f));

                    scene.Sync();
                    pool.Fill(0);
                    scene.Draw(views, bits, pages, pool);
                    Depth(pool.Read(0), pixels);

                    camera.Render();
                    var previous = RenderTexture.active;
                    RenderTexture.active = target;
                    seen.ReadPixels(new Rect(0, 0, Half, Height), 0, 0);
                    RenderTexture.active = previous;
                    var right = seen.GetPixels32();
                    for (int y = 0; y < Height; y++)
                        Array.Copy(right, y * Half, pixels, y * Width + Half, Half);

                    frame.SetPixels32(pixels);
                    File.WriteAllBytes(Path.Combine(directory, $"frame_{f:00000}.png"), frame.EncodeToPNG());
                }
            }
            finally
            {
                camera.targetTexture = null;
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
                UnityEngine.Object.DestroyImmediate(seen);
                UnityEngine.Object.DestroyImmediate(frame);
            }
        }

        // The pool as grey levels in the left half, page borders in blue. Texture
        // rows run bottom up; virtual row 0 is the top of the light's view.
        static unsafe void Depth(uint[] depth, Color32[] pixels)
        {
            const int top = (Height - Half) / 2, size = SyntheticPages.Size;
            var background = new Color32(0, 0, 0, 255);
            for (int y = 0; y < Height; y++)
                for (int x = 0; x < Half; x++)
                    pixels[y * Width + x] = background;
            for (int y = 0; y < Half; y++)
                for (int x = 0; x < Half; x++)
                {
                    int u0 = x * size / Half, u1 = Math.Max(u0 + 1, (x + 1) * size / Half);
                    int v0 = y * size / Half, v1 = Math.Max(v0 + 1, (y + 1) * size / Half);
                    float nearest = 0;
                    bool border = false;
                    for (int v = v0; v < v1; v++)
                        for (int u = u0; u < u1; u++)
                        {
                            uint bits = depth[v * size + u];
                            nearest = Mathf.Max(nearest, *(float*)&bits);
                            border |= u % 128 == 0 || v % 128 == 0;
                        }
                    byte grey = nearest > 0 ? (byte)(255f * Mathf.Clamp01((nearest - 0.42f) / 0.42f)) : (byte)12;
                    var c = new Color32(grey, grey, grey, 255);
                    if (border)
                        c = new Color32((byte)(grey / 2 + 20), (byte)(grey / 2 + 35), (byte)(grey / 2 + 70), 255);
                    pixels[(top + Half - 1 - y) * Width + x] = c;
                }
        }
    }
}
