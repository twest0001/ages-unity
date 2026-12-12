// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Cloth.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Cloth.Tests
{
    /// <summary>Make Cloth's iteration floor keeps a curtain from stretching in gusty wind (the cost of each iteration is paid every frame).</summary>
    public sealed class ClothQualityTests
    {
        readonly List<GameObject> _objects = new List<GameObject>();
        readonly List<string> _assets = new List<string>();
        ClothScheduler _scheduler;

        [TearDown]
        public void TearDown()
        {
            _scheduler?.Dispose();
            _scheduler = null;
            foreach (var go in _objects) if (go) Object.DestroyImmediate(go);
            _objects.Clear();
            foreach (var path in _assets) AssetDatabase.DeleteAsset(path);
            _assets.Clear();
        }

        static Mesh Grid(int nx, int ny, float width, float height)
        {
            var vertices = new List<Vector3>();
            var uvs = new List<Vector2>();
            var triangles = new List<int>();
            int columns = nx + 1;
            for (int y = 0; y <= ny; y++)
                for (int x = 0; x <= nx; x++)
                {
                    vertices.Add(new Vector3(x / (float)nx * width - width * 0.5f, -y / (float)ny * height, 0));
                    uvs.Add(new Vector2(x / (float)nx, 1 - y / (float)ny));
                }
            for (int y = 0; y < ny; y++)
                for (int x = 0; x < nx; x++)
                {
                    int a = y * columns + x, b = a + 1, c = a + columns, d = c + 1;
                    triangles.AddRange(new[] { a, b, c, b, d, c });
                }
            var mesh = new Mesh { name = "QualityGrid" };
            mesh.SetVertices(vertices);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateNormals();
            return mesh;
        }

        AgesCloth MakeCurtain()
        {
            var go = new GameObject("QualityCurtain");
            _objects.Add(go);
            go.transform.position = new Vector3(0, 3, 0);
            go.AddComponent<MeshFilter>().sharedMesh = Grid(8, 12, 1, 2);
            go.AddComponent<MeshRenderer>().sharedMaterial = new Material(Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard"));
            var options = MakeClothOptions.Default;
            options.hookWind = false;
            var r = MakeCloth.MakeAll(new[] { go }, options)[0];
            Assert.IsTrue(r.Ok, r.error);
            _assets.Add(AssetDatabase.GetAssetPath(r.asset));
            _objects.Add(r.clothObject);
            return r.cloth;
        }

        void Run(int frames)
        {
            for (int i = 0; i < frames; i++)
            {
                _scheduler.Tick(1f / 60f, i / 60f);
                _scheduler.Finish();
            }
        }

        static Mesh RenderMesh(AgesCloth cloth) => cloth.transform.Find("AGES cloth render").GetComponent<MeshFilter>().sharedMesh;

        static float Stretch(AgesCloth cloth, int[] triangles, float[] rest, out float p99)
        {
            var v = new List<Vector3>();
            RenderMesh(cloth).GetVertices(v);
            var s = new List<float>();
            for (int e = 0; e < rest.Length; e++)
            {
                int a = triangles[e * 2], b = triangles[e * 2 + 1];
                s.Add(Mathf.Abs((v[a] - v[b]).magnitude / rest[e] - 1));
            }
            s.Sort();
            p99 = s[(int)(s.Count * 0.99f)];
            return s[s.Count - 1];
        }

        static float Worst(int iterations, out float worstP99, AgesCloth cloth, ClothScheduler scheduler, GameObject windObject)
        {
            cloth.asset.defaultSettings.iterationCount = iterations;
            cloth.MarkChanged();
            var wind = windObject.GetComponent<AgesClothWind>();
            wind.speed = 9; wind.gustStrength = 0.8f; wind.gustFrequency = 1.5f;
            var mesh = cloth.Renderer.sharedMesh;
            var edges = new HashSet<(int, int)>();
            var tri = mesh.triangles;
            for (int i = 0; i < tri.Length; i += 3)
                for (int k = 0; k < 3; k++)
                {
                    int a = tri[i + k], b = tri[i + (k + 1) % 3];
                    edges.Add(a < b ? (a, b) : (b, a));
                }
            var pairs = new List<int>();
            foreach (var e in edges) { pairs.Add(e.Item1); pairs.Add(e.Item2); }
            for (int i = 0; i < 5; i++) { scheduler.Tick(1f / 60f, i / 60f); scheduler.Finish(); }
            var v0 = new List<Vector3>();
            RenderMesh(cloth).GetVertices(v0);
            var rest = new float[edges.Count];
            for (int e = 0; e < rest.Length; e++) rest[e] = (v0[pairs[e * 2]] - v0[pairs[e * 2 + 1]]).magnitude;
            float worst = 0; worstP99 = 0;
            for (int i = 5; i < 600; i++)
            {
                scheduler.Tick(1f / 60f, i / 60f);
                scheduler.Finish();
                float m = Stretch(cloth, pairs.ToArray(), rest, out float p99);
                if (m > worst) worst = m;
                if (p99 > worstP99) worstP99 = p99;
            }
            return worst;
        }

        [TestCase(6)]
        [TestCase(4)]
        [TestCase(3)]
        public void CurtainInGustsStaysWithinStretchBound(int iterations)
        {
            var cloth = MakeCurtain();
            var windObject = new GameObject("QualityWind");
            _objects.Add(windObject);
            windObject.AddComponent<AgesClothWind>();
            windObject.transform.rotation = Quaternion.Euler(0, 0, 0);
            _scheduler = new ClothScheduler { sleepFrames = 100000 };
            _scheduler.Add(cloth);
            float worst = Worst(iterations, out float p99, cloth, _scheduler, windObject);
            Debug.Log($"[quality] iterations {iterations}: worst edge stretch {worst:F4}, worst p99 {p99:F4}");
            Assert.Less(p99, 0.10f, "the curtain's edges stay near their rest length");
        }

        [Test]
        public void StoppedClothStaysWhereItWasAndResumesWithoutAJump()
        {
            var cloth = MakeCurtain();
            var windObject = new GameObject("QualityWind");
            _objects.Add(windObject);
            var wind = windObject.AddComponent<AgesClothWind>();
            wind.speed = 3; wind.gustStrength = 0.3f;
            _scheduler = new ClothScheduler { sleepFrames = 100000 };
            _scheduler.Add(cloth);
            for (int i = 0; i < 200; i++) { _scheduler.Tick(1f / 60f, i / 60f); _scheduler.Finish(); }
            var before = cloth.WorldBounds;
            _scheduler.stopAll = true;
            for (int i = 200; i < 400; i++) { _scheduler.Tick(1f / 60f, i / 60f); _scheduler.Finish(); }
            var stopped = cloth.WorldBounds;
            Debug.Log($"[stop] before {before.min.y:F4}/{before.center.x:F4} stopped {stopped.min.y:F4}/{stopped.center.x:F4}");
            Assert.AreEqual(before.min.y, stopped.min.y, 0.005f, "a stopped cloth does not move");
            Assert.AreEqual(before.center.x, stopped.center.x, 0.005f);
            _scheduler.stopAll = false;
            for (int i = 400; i < 403; i++) { _scheduler.Tick(1f / 60f, i / 60f); _scheduler.Finish(); }
            var resumed = cloth.WorldBounds;
            Assert.AreEqual(before.center.y, resumed.center.y, 0.1f, "resuming does not throw the cloth");
        }
    }
}
