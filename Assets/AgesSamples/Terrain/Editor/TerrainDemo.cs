// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Terrain demo, built in code and rendered in batch mode (no -quit):
//   -executeMethod Ages.Samples.Terrain.TerrainDemo.Run
// Runs the package validator, then renders. AGES_TERRAIN_STILLS=<folder> renders
// only the still frames into that folder; otherwise every frame goes to
// native/build/video_frames/terrain.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Terrain;
using Unity.Burst;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;
using Random = UnityEngine.Random;

namespace Ages.Samples.Terrain
{
    public static class TerrainDemo
    {
        const int Width = 1920, Height = 1080, Fps = 30, Frames = 30 * Fps;
        const float Half = 252f; // 8 x 8 components of 63 m
        static readonly int[] k_Stills = { 3 * Fps, 12 * Fps, 18 * Fps + 15, 22 * Fps, 28 * Fps };
        static readonly Vector3 k_Hill = new Vector3(-17f, 0f, 8f), k_Crater = new Vector3(18f, 0f, 4f);

        static AgesTerrainComponent s_Terrain;
        static Camera s_Camera;
        static RenderTexture s_Target;
        static Texture2D s_Pixels;
        static AnimationCurve[] s_Path;
        static string s_Folder;
        static bool s_Stills;
        static int s_Frame, s_Failures;
        static readonly List<Rigidbody> s_Balls = new List<Rigidbody>();
        static Material s_BallMaterial;

        public static void Run()
        {
            try
            {
                BurstCompiler.Options.EnableBurstCompileSynchronously = true;
                ShaderUtil.allowAsyncCompilation = false;
                s_Failures = Ages.Terrain.Tests.Validate.RunChecks();
                Build();
                EditorApplication.update += Step;
            }
            catch (Exception e) { Fail(e); }
        }

        static void Fail(Exception e)
        {
            Debug.LogError("AGES-FAIL terrain.demo " + e);
            EditorApplication.Exit(1);
        }

        static void Step()
        {
            try
            {
                if (s_Frame < Frames)
                {
                    float t = s_Frame / (float)Fps;
                    Simulate(s_Frame, t);
                    int still = Array.IndexOf(k_Stills, s_Frame);
                    if (!s_Stills || still >= 0)
                    {
                        Render();
                        var name = s_Stills ? $"still-{still + 1}-t{s_Frame / Fps:D2}s.png" : $"frame_{s_Frame:D5}.png";
                        File.WriteAllBytes(Path.Combine(s_Folder, name), s_Pixels.EncodeToPNG());
                    }
                    s_Frame++;
                    return;
                }
                EditorApplication.update -= Step;
                int fallen = s_Balls.Count(b => b.position.y < -15f);
                if (fallen == 0) s_Failures++;
                Debug.Log($"{(fallen > 0 ? "AGES-PASS" : "AGES-FAIL")} terrain.demo.balls_through_hole {fallen}/{s_Balls.Count}");
                var shader = Shader.Find("AGES/Terrain");
                foreach (var m in ShaderUtil.GetShaderMessages(shader))
                    Debug.Log($"AGES-SHADER {m.severity} {m.message} {m.file}:{m.line}");
                if (ShaderUtil.ShaderHasError(shader)) s_Failures++;
                Debug.Log($"{(s_Failures == 0 ? "AGES-PASS" : "AGES-FAIL")} terrain.demo done, failures {s_Failures}");
                EditorApplication.Exit(s_Failures == 0 ? 0 : 1);
            }
            catch (Exception e) { EditorApplication.update -= Step; Fail(e); }
        }

        static void Render()
        {
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            RenderPipeline.SubmitRenderRequest(s_Camera, request);
            RenderTexture.active = s_Target;
            s_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
        }

        // ---- the show ---------------------------------------------------------

        static void Brush(int op, Vector3 at, float radius, float strength, uint layer = 0, float falloff = 0.8f)
        {
            s_Terrain.Apply(new AgesTerrainBrush
            {
                op = op, layer = layer, radius = radius, strength = strength, falloff = falloff,
                center = new AgesVec3 { x = at.x, y = at.y, z = at.z },
            });
        }

        static void Simulate(int f, float t)
        {
            bool In(float a, float b) => f >= (int)(a * Fps) && f < (int)(b * Fps);
            if (In(8.5f, 13f)) Brush(AgesTerrainH.AGES_TERRAIN_BRUSH_RAISE, k_Hill, 22f, 15f / (4.5f * Fps));
            if (In(11f, 13.5f)) Brush(AgesTerrainH.AGES_TERRAIN_BRUSH_PAINT, k_Hill, 12f, 0.06f, 2);
            if (In(12.5f, 16.5f)) Brush(AgesTerrainH.AGES_TERRAIN_BRUSH_RAISE, k_Crater, 19f, -11f / (4f * Fps));
            if (In(14f, 16.5f)) Brush(AgesTerrainH.AGES_TERRAIN_BRUSH_PAINT, k_Crater, 15f, 0.06f, 3);
            if (In(20.5f, 22f))
                Brush(AgesTerrainH.AGES_TERRAIN_BRUSH_HOLE, k_Crater, 1.5f + 5f * (t - 20.5f) / 1.5f, 1f, 0, 0f);

            if (In(17f, 20f) && f % 3 == 0)
            {
                float a = f * 0.8f;
                Spawn(k_Crater + new Vector3(Mathf.Cos(a) * 11f, 6f, Mathf.Sin(a) * 11f));
                if (f % 6 == 0) Spawn(k_Hill + new Vector3(6f, 20f, Mathf.Sin(a) * 4f));
            }
            Physics.Simulate(0.5f / Fps);
            Physics.Simulate(0.5f / Fps);

            Shader.SetGlobalFloat("_AgesDebugLod", Mathf.SmoothStep(0f, 1f, (t - 25f) / 1.5f));
            s_Camera.transform.position = new Vector3(s_Path[0].Evaluate(t), s_Path[1].Evaluate(t), s_Path[2].Evaluate(t));
            s_Camera.transform.LookAt(new Vector3(s_Path[3].Evaluate(t), s_Path[4].Evaluate(t), s_Path[5].Evaluate(t)));
        }

        static void Spawn(Vector3 at)
        {
            var ball = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            ball.transform.position = at;
            ball.transform.localScale = Vector3.one * 1.6f;
            ball.GetComponent<MeshRenderer>().sharedMaterial = s_BallMaterial;
            var body = ball.AddComponent<Rigidbody>();
            body.collisionDetectionMode = CollisionDetectionMode.ContinuousDynamic;
            s_Balls.Add(body);
        }

        // ---- the scene --------------------------------------------------------

        static void Build()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Random.InitState(7);
            Physics.simulationMode = SimulationMode.Script;
            s_Stills = Environment.GetEnvironmentVariable("AGES_TERRAIN_STILLS") is string dir && dir.Length > 0;
            s_Folder = s_Stills
                ? Environment.GetEnvironmentVariable("AGES_TERRAIN_STILLS")
                : Path.Combine(Directory.GetParent(Application.dataPath).FullName, "native/build/video_frames/terrain");
            Directory.CreateDirectory(s_Folder);

            Quality();
            Environment3D();
            var asset = MakeAsset();

            var go = new GameObject("terrain");
            go.transform.position = new Vector3(-Half, 0f, -Half);
            s_Terrain = go.AddComponent<AgesTerrainComponent>();
            s_Terrain.lodDistribution = 1.7f; // tighter than the default so the video shows several levels
            s_Terrain.lod0Distribution = 1.25f;
            s_Terrain.lod0ScreenSize = 0.8f;
            s_Terrain.SetAsset(asset);
            if (!s_Terrain.IsCreated) throw new Exception("terrain not created: " + TerrainSystem.Error);
            go.AddComponent<AgesTerrainCollider>();

            var grass = go.AddComponent<AgesTerrainGrass>();
            var clump = GrassMesh();
            grass.varieties.Add(new AgesTerrainGrass.Variety
            {
                mesh = clump, material = Lit(new Color(0.33f, 0.52f, 0.12f), true), layer = 0,
                density = 450f, cullDistance = 165f, scale = new Vector2(0.7f, 1.3f),
            });
            grass.varieties.Add(new AgesTerrainGrass.Variety
            {
                mesh = clump, material = Lit(new Color(0.22f, 0.36f, 0.08f), true), layer = 1,
                density = 180f, cullDistance = 165f, scale = new Vector2(0.8f, 1.6f),
            });
            grass.cellsPerFrame = 0;
            grass.Refresh();

            var foliage = go.AddComponent<AgesTerrainFoliage>();
            var bark = new Texture2D(2, 1, TextureFormat.RGBA32, false) { filterMode = FilterMode.Point };
            bark.SetPixels(new[] { new Color(0.23f, 0.15f, 0.09f), new Color(0.09f, 0.24f, 0.11f) });
            bark.Apply();
            var tree = Lit(Color.white, false);
            tree.SetTexture("_BaseMap", bark);
            foliage.types.Add(new AgesTerrainFoliage.PlantType
            {
                mesh = TreeMesh(), material = tree, layer = 1, density = 0.12f, radius = 2.2f,
                scale = new Vector2(0.8f, 1.9f),
            });
            foliage.Regenerate();

            s_BallMaterial = Lit(new Color(0.95f, 0.36f, 0.05f), false);
            s_BallMaterial.SetFloat("_Smoothness", 0.6f);

            // time, camera position, look-at point
            float[][] keys =
            {
                new[] { 0f, -30f, 17f, -135f, 0f, 3f, -40f },
                new[] { 8f, -12f, 27f, -70f, 0f, 2f, 2f },
                new[] { 15f, -2f, 33f, -60f, 1f, 2f, 5f },
                new[] { 22f, 20f, 37f, -48f, 8f, -3f, 5f },
                new[] { 26f, 45f, 120f, -170f, 0f, 0f, 10f },
                new[] { 30f, 60f, 165f, -240f, 0f, 0f, 20f },
            };
            s_Path = new AnimationCurve[6];
            for (int c = 0; c < 6; c++)
            {
                s_Path[c] = new AnimationCurve(keys.Select(k => new Keyframe(k[0], k[c + 1])).ToArray());
                for (int i = 0; i < keys.Length; i++) s_Path[c].SmoothTangents(i, 0f);
            }

            s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            s_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            Simulate(0, 0f);
            Render(); // the first render comes out dark while shaders and shadows are set up
        }

        static void Quality()
        {
            var source = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (source == null) throw new Exception("no URP asset");
            var urp = Object.Instantiate(source);
            urp.shadowDistance = 260f;
            urp.shadowCascadeCount = 4;
            urp.mainLightShadowmapResolution = 4096;
            var so = new SerializedObject(urp);
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = 3; // high
            so.ApplyModifiedPropertiesWithoutUndo();
            QualitySettings.renderPipeline = urp;
        }

        static void Environment3D()
        {
            var sun = new GameObject("sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.color = new Color(1f, 0.93f, 0.82f);
            sun.intensity = 1.5f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(34f, -48f, 0f);
            RenderSettings.sun = sun;
            var sky = new Material(Shader.Find("Skybox/Procedural"));
            sky.SetColor("_GroundColor", new Color(0.36f, 0.43f, 0.52f));
            RenderSettings.skybox = sky;
            RenderSettings.ambientMode = AmbientMode.Trilight;
            RenderSettings.ambientSkyColor = new Color(0.45f, 0.56f, 0.72f);
            RenderSettings.ambientEquatorColor = new Color(0.4f, 0.42f, 0.4f);
            RenderSettings.ambientGroundColor = new Color(0.18f, 0.16f, 0.12f);
            RenderSettings.fog = true;
            RenderSettings.fogMode = FogMode.Linear;
            RenderSettings.fogColor = new Color(0.66f, 0.74f, 0.82f);
            RenderSettings.fogStartDistance = 180f;
            RenderSettings.fogEndDistance = 900f;

            s_Camera = new GameObject("camera") { tag = "MainCamera" }.AddComponent<Camera>();
            s_Camera.fieldOfView = 55f;
            s_Camera.nearClipPlane = 0.5f;
            s_Camera.farClipPlane = 1500f;
            var data = s_Camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
        }

        static float Fbm(float x, float y) =>
            Mathf.PerlinNoise(x, y) * 0.65f + Mathf.PerlinNoise(x * 2.7f + 31f, y * 2.7f + 17f) * 0.25f
            + Mathf.PerlinNoise(x * 7.1f + 5f, y * 7.1f + 71f) * 0.1f;

        static float Ground(float x, float z)
        {
            float r = Mathf.Sqrt(x * x + z * z);
            float hills = (Fbm(x * 0.011f + 10f, z * 0.011f + 10f) - 0.4f) * 55f;
            return hills * Mathf.SmoothStep(0f, 1f, (r - 55f) / 110f) + (Fbm(x * 0.05f, z * 0.05f) - 0.5f) * 1.6f;
        }

        static AgesTerrainAsset MakeAsset()
        {
            var asset = ScriptableObject.CreateInstance<AgesTerrainAsset>();
            asset.componentsX = asset.componentsY = 8;
            asset.subsectionVerts = 64;
            asset.layers = new[]
            {
                Layer("meadow", new Color(0.23f, 0.36f, 0.09f), new Color(0.37f, 0.52f, 0.14f)),
                Layer("forest", new Color(0.12f, 0.17f, 0.06f), new Color(0.24f, 0.28f, 0.10f)),
                Layer("rock", new Color(0.28f, 0.27f, 0.26f), new Color(0.56f, 0.53f, 0.49f)),
                Layer("dirt", new Color(0.30f, 0.20f, 0.11f), new Color(0.52f, 0.38f, 0.22f)),
            };
            int nx = asset.GridX, ny = asset.GridY, n = nx * ny;
            var heights = new ushort[n];
            var weights = new byte[n * 4];
            for (int y = 0; y < ny; y++)
                for (int x = 0; x < nx; x++)
                {
                    float wx = x - Half, wz = y - Half;
                    float h = Ground(wx, wz);
                    heights[y * nx + x] = (ushort)Mathf.Clamp(32768f + h * 128f, 0f, 65535f);
                    float slope = new Vector2(Ground(wx + 1f, wz) - h, Ground(wx, wz + 1f) - h).magnitude;
                    float rock = Mathf.SmoothStep(0f, 1f, (slope - 0.38f) / 0.2f);
                    float path = 1f - Mathf.SmoothStep(0f, 1f, (Mathf.Abs(wx - 14f * Mathf.Sin(wz * 0.035f) + 6f) - 3f) / 2f);
                    path *= 1f - Mathf.SmoothStep(0f, 1f, (wz + 40f) / 14f);
                    float forest = Mathf.SmoothStep(0f, 1f, (Mathf.Sqrt(wx * wx + wz * wz) - 58f) / 14f)
                                   * Mathf.SmoothStep(0f, 1f, (Fbm(wx * 0.02f + 40f, wz * 0.02f) - 0.38f) / 0.1f);
                    float left = 1f;
                    int Take(float share) { float v = left * share; left -= v; return Mathf.RoundToInt(v * 255f); }
                    int d = Take(path), r = Take(rock), fo = Take(forest);
                    int i = y * nx + x;
                    weights[3 * n + i] = (byte)d;
                    weights[2 * n + i] = (byte)r;
                    weights[n + i] = (byte)fo;
                    weights[i] = (byte)Mathf.Max(0, 255 - d - r - fo);
                }
            asset.SetData(heights, weights);
            return asset;
        }

        static AgesTerrainLayer Layer(string name, Color dark, Color light)
        {
            const int size = 256;
            var texture = new Texture2D(size, size, TextureFormat.RGBA32, true) { name = name, anisoLevel = 8 };
            var pixels = new Color[size * size];
            for (int y = 0; y < size; y++)
                for (int x = 0; x < size; x++)
                {
                    // Cross-faded so the texture repeats without a seam.
                    float u = x / (float)size, v = y / (float)size;
                    float n = Mathf.Lerp(Mathf.Lerp(Fbm(u * 9f, v * 9f), Fbm(u * 9f - 9f, v * 9f), u),
                                         Mathf.Lerp(Fbm(u * 9f, v * 9f - 9f), Fbm(u * 9f - 9f, v * 9f - 9f), u), v);
                    pixels[y * size + x] = Color.Lerp(dark, light, (n - 0.5f) * 2.4f + 0.5f + (Random.value - 0.5f) * 0.4f);
                }
            texture.SetPixels(pixels);
            texture.Apply(true);
            var layer = ScriptableObject.CreateInstance<AgesTerrainLayer>();
            layer.name = name;
            layer.albedo = texture;
            layer.tiling = 9f;
            layer.smoothness = 0.05f;
            return layer;
        }

        static Material Lit(Color color, bool twoSided)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit")) { enableInstancing = true };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", 0.05f);
            if (twoSided) material.SetFloat("_Cull", 0f);
            return material;
        }

        static Mesh GrassMesh()
        {
            var v = new List<Vector3>();
            var n = new List<Vector3>();
            var tris = new List<int>();
            for (int b = 0; b < 9; b++)
            {
                float a = Random.value * Mathf.PI * 2f;
                var root = new Vector3(Random.Range(-0.35f, 0.35f), 0f, Random.Range(-0.35f, 0.35f));
                var side = new Vector3(Mathf.Cos(a), 0f, Mathf.Sin(a)) * 0.035f;
                var lean = new Vector3(Random.Range(-0.18f, 0.18f), Random.Range(0.3f, 0.6f), Random.Range(-0.18f, 0.18f));
                int s = v.Count;
                v.Add(root - side); v.Add(root + side); v.Add(root + lean);
                for (int i = 0; i < 3; i++) n.Add(Vector3.up);
                tris.Add(s); tris.Add(s + 2); tris.Add(s + 1);
            }
            var mesh = new Mesh();
            mesh.SetVertices(v);
            mesh.SetNormals(n);
            mesh.SetTriangles(tris, 0);
            return mesh;
        }

        static Mesh TreeMesh()
        {
            var v = new List<Vector3>();
            var uv = new List<Vector2>();
            var tris = new List<int>();
            void Cone(float y0, float y1, float r0, float r1, float u)
            {
                const int sides = 9;
                for (int i = 0; i < sides; i++)
                {
                    float a = i * Mathf.PI * 2f / sides, b = (i + 1) * Mathf.PI * 2f / sides;
                    int s = v.Count;
                    v.Add(new Vector3(Mathf.Cos(a) * r0, y0, Mathf.Sin(a) * r0));
                    v.Add(new Vector3(Mathf.Cos(a) * r1, y1, Mathf.Sin(a) * r1));
                    v.Add(new Vector3(Mathf.Cos(b) * r1, y1, Mathf.Sin(b) * r1));
                    v.Add(new Vector3(Mathf.Cos(b) * r0, y0, Mathf.Sin(b) * r0));
                    for (int k = 0; k < 4; k++) uv.Add(new Vector2(u, 0.5f));
                    tris.AddRange(new[] { s, s + 1, s + 2, s, s + 2, s + 3 });
                }
            }
            Cone(-0.2f, 1.2f, 0.2f, 0.15f, 0.25f);
            Cone(0.9f, 2.4f, 1.3f, 0f, 0.75f);
            Cone(1.7f, 3.1f, 1.05f, 0f, 0.75f);
            Cone(2.5f, 3.9f, 0.75f, 0f, 0.75f);
            var mesh = new Mesh();
            mesh.SetVertices(v);
            mesh.SetUVs(0, uv);
            mesh.SetTriangles(tris, 0);
            mesh.RecalculateNormals();
            return mesh;
        }
    }
}
