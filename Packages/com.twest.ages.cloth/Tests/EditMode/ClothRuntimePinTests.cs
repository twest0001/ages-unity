// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Cloth.EditorTools;
using NUnit.Framework;
using Unity.Collections;
using UnityEditor;
using UnityEngine;

namespace Ages.Cloth.Tests
{
    /// <summary>Runtime pins, force readback, tearing and particle read/write on a sheet pinned only at runtime (a tarp).</summary>
    public sealed class ClothRuntimePinTests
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

        static Mesh Grid(int n, float size)
        {
            var vertices = new List<Vector3>();
            var uvs = new List<Vector2>();
            var triangles = new List<int>();
            for (int y = 0; y <= n; y++)
                for (int x = 0; x <= n; x++)
                {
                    vertices.Add(new Vector3(x / (float)n * size - size * 0.5f, -y / (float)n * size, 0));
                    uvs.Add(new Vector2(x / (float)n, 1 - y / (float)n));
                }
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++)
                {
                    int a = y * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
                    triangles.AddRange(new[] { a, b, c, b, d, c });
                }
            var mesh = new Mesh { name = "TarpGrid" };
            mesh.SetVertices(vertices);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateNormals();
            return mesh;
        }

        // A 1 m sheet with no painted pins and a large max distance everywhere: only runtime pins hold it.
        AgesCloth MakeTarp()
        {
            var go = new GameObject("Tarp");
            _objects.Add(go);
            go.transform.position = new Vector3(0, 3, 0);
            go.AddComponent<MeshFilter>().sharedMesh = Grid(10, 1);
            go.AddComponent<MeshRenderer>().sharedMaterial = new Material(Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard"));
            var options = MakeClothOptions.Default;
            options.hookWind = false;
            options.pinTop = false;
            options.pinNearGeometry = false;
            options.autoColliders = false;
            options.fullResolution = true;
            var r = MakeCloth.MakeAll(new[] { go }, options)[0];
            Assert.IsTrue(r.Ok, r.error);
            _assets.Add(AssetDatabase.GetAssetPath(r.asset));
            _objects.Add(r.clothObject);
            foreach (var lod in r.asset.lods)
            {
                var values = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
                for (int i = 0; i < values.Length; i++) values[i] = 100;
            }
            Assert.IsTrue(r.asset.Cook(), r.asset.CookError);
            r.cloth.allowSleep = false;
            _scheduler = new ClothScheduler();
            _scheduler.Add(r.cloth);
            Run(2);
            Assert.IsTrue(r.cloth.IsSimulating, r.cloth.Error);
            Assert.Greater(r.cloth.ParticleCount, 0);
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

        // The top-left (side -1) or top-right (side +1) particle of the sheet, at rest, in world space.
        static int Corner(AgesCloth cloth, int side, out Vector3 world)
        {
            var lod = cloth.asset.lods[0];
            float top = float.MinValue;
            foreach (var p in lod.positions) top = Mathf.Max(top, p.y);
            int best = -1;
            for (int i = 0; i < lod.positions.Length; i++)
                if (lod.positions[i].y > top - 1e-3f && (best < 0 || side * lod.positions[i].x > side * lod.positions[best].x)) best = i;
            world = cloth.transform.TransformPoint(lod.positions[best]);
            return best;
        }

        [Test]
        public void PinsHoldTheSheetAndReportItsWeight()
        {
            var cloth = MakeTarp();
            int a = Corner(cloth, -1, out var wa), b = Corner(cloth, 1, out var wb);
            int pa = cloth.AddPin(a, wa), pb = cloth.AddPin(b, wb);
            Assert.AreEqual(2, cloth.PinCount);
            Run(240);
            Assert.IsTrue(cloth.TryGetPin(pa, out var sa));
            Assert.IsTrue(cloth.TryGetPin(pb, out var sb));
            Assert.AreEqual(ClothPinStatus.Holding, sa.status);
            Assert.AreEqual(ClothPinStatus.Holding, sb.status);
            Assert.Less((sa.position - wa).magnitude, 0.02f, "a rigid pin keeps its particle on the target");
            Assert.Greater(sa.force.y, 0, "the pin holds the sheet up");
            Assert.AreEqual(sa.force.y, sb.force.y, 0.25f * sa.force.y, "both corners carry about the same weight");
            Assert.GreaterOrEqual(sa.peakForce, sa.force.magnitude * 0.99f);

            var middle = cloth.GetParticlePosition(cloth.FindNearestParticle(cloth.transform.position + new Vector3(0, -0.5f, 0)));
            Assert.Greater(middle.y, 3 - 1.5f, "the sheet hangs from its pins instead of falling");
        }

        [Test]
        public void PinBreaksUnderLoadRaisesTheEventAndRearms()
        {
            var cloth = MakeTarp();
            int a = Corner(cloth, -1, out var wa);
            int pin = cloth.AddPin(a, wa, 1, 0, 1e-4f);
            var breaks = new List<ClothPinBreak>();
            cloth.PinBroke += (c, e) => breaks.Add(e);
            Run(30);
            Assert.AreEqual(1, breaks.Count, "the pin breaks once");
            Assert.AreEqual(pin, breaks[0].pin);
            Assert.AreEqual(a, breaks[0].particle);
            Assert.Greater(breaks[0].force.magnitude, 1e-4f);
            cloth.TryGetPin(pin, out var state);
            Assert.AreEqual(ClothPinStatus.Released, state.status);
            Run(30);
            Assert.Less(cloth.GetParticlePosition(a).y, wa.y - 0.1f, "a broken pin lets the sheet fall");

            cloth.SetPinLimits(pin, 1, 0, 0);
            cloth.RearmPin(pin);
            Run(120);
            cloth.TryGetPin(pin, out state);
            Assert.AreEqual(ClothPinStatus.Holding, state.status);
            Assert.Less((state.position - wa).magnitude, 0.05f, "a re-armed pin pulls its particle back to the target");
            Assert.AreEqual(1, breaks.Count);
        }

        [Test]
        public void AnchorComponentFollowsItsTransform()
        {
            var cloth = MakeTarp();
            Corner(cloth, -1, out var wa);
            int b = Corner(cloth, 1, out var wb);
            cloth.AddPin(b, wb);
            var go = new GameObject("Stake");
            _objects.Add(go);
            go.transform.position = wa;
            var anchor = go.AddComponent<AgesClothAnchor>();
            anchor.cloth = cloth;
            anchor.searchRadius = 0.05f;
            Assert.IsTrue(anchor.TryAttach());
            Assert.AreEqual(2, cloth.PinCount);
            Run(120);
            Assert.IsTrue(anchor.IsHolding);
            Assert.Less(anchor.Force.y, 0, "the cloth pulls the stake down");

            go.transform.position = wa + new Vector3(-0.3f, 0.2f, 0.2f);
            Run(120);
            Assert.Less((anchor.State.position - go.transform.position).magnitude, 0.03f, "the pinned particle follows the stake");

            anchor.Release();
            Assert.AreEqual(1, cloth.PinCount);
        }

        [Test]
        public void SheetTearsPastItsStretchLimitAndRepairs()
        {
            var cloth = MakeTarp();
            cloth.tearStretch = 3f;
            cloth.maxTearsPerFrame = 4;
            int a = Corner(cloth, -1, out var wa), b = Corner(cloth, 1, out var wb);
            cloth.AddPin(a, wa);
            int pb = cloth.AddPin(b, wb);
            var torn = new List<ClothTear>();
            cloth.Torn += (c, e) => torn.Add(e);
            Run(60);
            Assert.AreEqual(0, torn.Count, "a sheet hanging from two corners does not tear at 3x");

            for (int i = 1; i <= 120 && torn.Count == 0; i++)
            {
                cloth.SetPinTarget(pb, wb + new Vector3(0.05f * i, 0, 0));
                Run(1);
            }
            Run(30);
            Assert.Greater(torn.Count, 0, "dragging one corner far away rips the sheet");
            Assert.AreEqual(torn.Count, cloth.Tears.Count);
            Assert.Greater(torn[0].stretch, 3f);
            Assert.AreNotEqual(torn[0].a, torn[0].b);
            Assert.Greater(cloth.HiddenTriangleCount, 0, "torn triangles are not drawn");

            var pairs = new List<int>();
            foreach (var t in cloth.Tears) { pairs.Add(t.a); pairs.Add(t.b); }
            cloth.tearStretch = 0;
            cloth.SetPinTarget(pb, wb, teleport: true);
            cloth.RepairTears();
            Run(1);
            Assert.AreEqual(0, cloth.Tears.Count);
            Assert.AreEqual(0, cloth.HiddenTriangleCount, "a repaired sheet is drawn whole");

            // Replaying the pairs (as another machine would) tears the same edges again.
            torn.Clear();
            cloth.TearEdges(pairs);
            Run(1);
            Assert.AreEqual(pairs.Count / 2, cloth.Tears.Count);
            Assert.AreEqual(pairs.Count / 2, torn.Count, "replayed tears raise the event too");
            Assert.AreEqual(0f, cloth.Tears[0].stretch);
        }

        [Test]
        public void ParticlesReadAndWriteRoundTrip()
        {
            var cloth = MakeTarp();
            int a = Corner(cloth, -1, out var wa), b = Corner(cloth, 1, out var wb);
            cloth.AddPin(a, wa);
            cloth.AddPin(b, wb);
            Run(30);
            int n = cloth.ParticleCount;
            using (var read = new NativeArray<Vector3>(n, Allocator.Temp))
            using (var write = new NativeArray<Vector3>(n, Allocator.Temp))
            {
                Assert.AreEqual(n, cloth.ReadParticles(read));
                Assert.AreEqual(0, cloth.ReadParticles(new NativeArray<Vector3>(0, Allocator.Temp)), "a too-small array gets nothing");
                for (int i = 0; i < n; i++) Assert.IsFalse(float.IsNaN(read[i].x));
                Assert.Less((read[a] - wa).magnitude, 0.02f);
                Assert.AreEqual(read[a], cloth.GetParticlePosition(a));

                var w = write;
                for (int i = 0; i < n; i++) w[i] = read[i] + new Vector3(0, 0, 0.25f);
                Assert.IsTrue(cloth.WriteParticles(write));
                Assert.AreEqual(n, cloth.ReadParticles(read));
                for (int i = 0; i < n; i += 7) Assert.Less((read[i] - write[i]).magnitude, 1e-3f, "written positions read back");
            }
            Run(60);
            Assert.Less((cloth.GetParticlePosition(a) - wa).magnitude, 0.02f, "the pins pull the sheet back");
        }
    }
}
