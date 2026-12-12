// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Cloth.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Cloth.Tests
{
    /// <summary>A cloth at rest with nothing changing stops being simulated and wakes when something does.</summary>
    public sealed class ClothSleepTests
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
            var mesh = new Mesh { name = "SleepGrid" };
            mesh.SetVertices(vertices);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateNormals();
            return mesh;
        }

        AgesCloth MakeCurtain()
        {
            var go = new GameObject("SleepCurtain");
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

        [Test]
        public void CalmClothSleepsAndWakesWhenItsAnchorMoves()
        {
            var cloth = MakeCurtain();
            _scheduler = new ClothScheduler { sleepFrames = 20 };
            _scheduler.Add(cloth);
            Run(2);
            Assert.AreEqual(0, _scheduler.SleepingCount, "a cloth that has just started is simulated");
            Run(600);
            Assert.AreEqual(1, _scheduler.SleepingCount, "it settles and goes to sleep");

            var bounds = cloth.WorldBounds;
            Run(30);
            Assert.AreEqual(1, _scheduler.SleepingCount);
            Assert.AreEqual(bounds.center.y, cloth.WorldBounds.center.y, 1e-6f, "a sleeping cloth does not move");

            cloth.transform.position += new Vector3(0.5f, 0, 0);
            Run(1);
            Assert.AreEqual(0, _scheduler.SleepingCount, "moving the cloth wakes it");
            Run(5);
            Assert.AreNotEqual(bounds.center.x, cloth.WorldBounds.center.x, "and it follows");
        }

        [Test]
        public void ClothThatMayNotSleepKeepsSimulating()
        {
            var cloth = MakeCurtain();
            cloth.allowSleep = false;
            _scheduler = new ClothScheduler { sleepFrames = 20 };
            _scheduler.Add(cloth);
            Run(600);
            Assert.AreEqual(0, _scheduler.SleepingCount);
        }
    }
}
