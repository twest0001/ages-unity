// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Destruct.Tests
{
    /// <summary>
    /// DestructCollectionBuild.BuildMany: the same collections as Rebuild one by one (byte for byte), on worker threads,
    /// and the disk cache gives the same collections back without building.
    /// </summary>
    public class DestructBuildManyTests
    {
        readonly List<Object> _made = new List<Object>();
        Mesh _box;
        string _cache;

        [SetUp]
        public void SetUp()
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            _box = Object.Instantiate(cube.GetComponent<MeshFilter>().sharedMesh);
            Object.DestroyImmediate(cube);
            _made.Add(_box);
            _cache = Path.Combine(Path.GetTempPath(), "ages-destruct-cache-test-" + System.Guid.NewGuid().ToString("N"));
        }

        [TearDown]
        public void TearDown()
        {
            DestructCollectionBuild.CacheDirectory = null;
            foreach (var o in _made)
            {
                if (o is DestructCollectionAsset a && a.renderMesh != null) Object.DestroyImmediate(a.renderMesh);
                if (o != null) Object.DestroyImmediate(o);
            }
            _made.Clear();
            if (Directory.Exists(_cache)) Directory.Delete(_cache, true);
        }

        // a spread of recipes: Voronoi of several sizes and seeds, slices, bricks, two steps deep
        static FractureRecipe Recipe(int i)
        {
            var steps = new List<FractureStep>();
            switch (i % 4)
            {
                case 0: steps.Add(new FractureStep { method = FractureMethod.Voronoi, pieces = 6 + i, seed = 11 + i, jitter = 0.5f }); break;
                case 1: steps.Add(new FractureStep { method = FractureMethod.Slices, slices = new Vector3Int(2, 3, 1), seed = i, jitter = 0.4f }); break;
                case 2: steps.Add(new FractureStep { method = FractureMethod.Brick, brickSize = new Vector3(0.25f, 0.12f, 0.5f), seed = i, jitter = 0.05f }); break;
                default:
                    steps.Add(new FractureStep { method = FractureMethod.Voronoi, pieces = 5, seed = i });
                    steps.Add(new FractureStep { method = FractureMethod.Voronoi, pieces = 3, seed = i + 1, jitter = 0.5f });
                    break;
            }
            return new FractureRecipe { steps = steps };
        }

        DestructCollectionAsset Unbuilt(int i)
        {
            var a = ScriptableObject.CreateInstance<DestructCollectionAsset>();
            a.name = "Test " + i;
            a.sourceMesh = _box;
            a.recipe = Recipe(i);
            _made.Add(a);
            return a;
        }

        static void AssertSame(DestructCollectionAsset a, DestructCollectionAsset b, string what)
        {
            Assert.IsTrue(b.IsBuilt, what + ": built");
            CollectionAssert.AreEqual(a.cooked, b.cooked, what + ": cooked bytes");
            Assert.AreEqual(a.nodeCount, b.nodeCount, what + ": nodes");
            Assert.AreEqual(a.hulls.Length, b.hulls.Length, what + ": hulls");
            for (int h = 0; h < a.hulls.Length; h++) CollectionAssert.AreEqual(a.hulls[h].blob, b.hulls[h].blob, what + ": hull " + h);
            Assert.AreEqual(a.partHulls.Length, b.partHulls.Length, what + ": part hulls");
            CollectionAssert.AreEqual(a.submeshMaterials, b.submeshMaterials, what + ": submesh materials");
            Assert.AreEqual(a.interiorMaterialId, b.interiorMaterialId, what + ": interior id");
            CollectionAssert.AreEqual(a.renderMesh.vertices, b.renderMesh.vertices, what + ": render vertices");
            CollectionAssert.AreEqual(a.renderMesh.triangles, b.renderMesh.triangles, what + ": render triangles");
            var ua = new List<Vector2>(); var ub = new List<Vector2>();
            a.renderMesh.GetUVs(3, ua); b.renderMesh.GetUVs(3, ub);
            CollectionAssert.AreEqual(ua, ub, what + ": vertex nodes");
        }

        [Test]
        public void BuildMany_GivesTheSameBytesAsRebuildOneByOne()
        {
            const int N = 12;
            var serial = new List<DestructCollectionAsset>(); var parallel = new List<DestructCollectionAsset>();
            for (int i = 0; i < N; i++)
            {
                var s = Unbuilt(i); DestructCollectionBuild.Rebuild(s); serial.Add(s);
                parallel.Add(Unbuilt(i));
            }
            DestructCollectionBuild.BuildMany(parallel, 4);
            Assert.IsFalse(DestructCollectionBuild.Busy, "not busy once done");
            Assert.AreEqual(N, DestructCollectionBuild.LastBatch.built);
            for (int i = 0; i < N; i++) AssertSame(serial[i], parallel[i], "collection " + i);
        }

        [Test]
        public void BuildMany_MoreThanOneBatchAndRepeatsWork()
        {
            var list = new List<DestructCollectionAsset>();
            for (int i = 0; i < 40; i++) list.Add(Unbuilt(i % 5));   // more than one batch of builders, the same recipe many times
            DestructCollectionBuild.BuildMany(list, 3);
            for (int i = 5; i < list.Count; i++) AssertSame(list[i % 5], list[i], "repeat " + i);
        }

        [Test]
        public void Cache_SecondBuildReadsTheSameCollections()
        {
            DestructCollectionBuild.CacheDirectory = _cache;
            var first = new List<DestructCollectionAsset>(); var second = new List<DestructCollectionAsset>();
            for (int i = 0; i < 6; i++) { first.Add(Unbuilt(i)); second.Add(Unbuilt(i)); }
            DestructCollectionBuild.BuildMany(first);
            Assert.AreEqual((6, 0), (DestructCollectionBuild.LastBatch.built, DestructCollectionBuild.LastBatch.cached));
            Assert.AreEqual(6, Directory.GetFiles(_cache, "*.agdc", SearchOption.AllDirectories).Length);
            DestructCollectionBuild.BuildMany(second);
            Assert.AreEqual((0, 6), (DestructCollectionBuild.LastBatch.built, DestructCollectionBuild.LastBatch.cached));
            for (int i = 0; i < 6; i++) AssertSame(first[i], second[i], "cached " + i);
        }

        [Test]
        public void Cache_ADifferentRecipeOrSourceIsAMiss()
        {
            DestructCollectionBuild.CacheDirectory = _cache;
            DestructCollectionBuild.BuildMany(new List<DestructCollectionAsset> { Unbuilt(1) });
            var other = Unbuilt(1); other.recipe.steps[0].seed += 1;
            var moved = Unbuilt(1); var m = Object.Instantiate(_box); _made.Add(m);
            var v = m.vertices; for (int i = 0; i < v.Length; i++) v[i] *= 1.001f; m.vertices = v; moved.sourceMesh = m;   // a hair bigger, still closed
            DestructCollectionBuild.BuildMany(new List<DestructCollectionAsset> { other });
            Assert.AreEqual((1, 0), (DestructCollectionBuild.LastBatch.built, DestructCollectionBuild.LastBatch.cached), "another seed builds");
            DestructCollectionBuild.BuildMany(new List<DestructCollectionAsset> { moved });
            Assert.AreEqual((1, 0), (DestructCollectionBuild.LastBatch.built, DestructCollectionBuild.LastBatch.cached), "another source builds");
        }

        [Test]
        public void Cache_ACutShortFileIsBuiltAgain()
        {
            DestructCollectionBuild.CacheDirectory = _cache;
            DestructCollectionBuild.BuildMany(new List<DestructCollectionAsset> { Unbuilt(2) });
            var f = Directory.GetFiles(_cache, "*.agdc", SearchOption.AllDirectories)[0];
            var bytes = File.ReadAllBytes(f); File.WriteAllBytes(f, System.Array.ConvertAll(new byte[bytes.Length / 2], _ => (byte)0));
            UnityEngine.TestTools.LogAssert.ignoreFailingMessages = true;
            var again = Unbuilt(2);
            DestructCollectionBuild.BuildMany(new List<DestructCollectionAsset> { again });
            Assert.IsTrue(again.IsBuilt);
            Assert.AreEqual(1, DestructCollectionBuild.LastBatch.built);
        }

        [Test]
        public void BuildMany_TimingAgainstOneByOne()
        {
            // logs only (lane machines are shared): DESTRUCT-BUILDMANY serial X ms, parallel Y ms on N workers
            const int N = 40;
            var serial = new List<DestructCollectionAsset>(); var parallel = new List<DestructCollectionAsset>();
            for (int i = 0; i < N; i++) { serial.Add(Unbuilt(i)); parallel.Add(Unbuilt(i)); }
            var sw = System.Diagnostics.Stopwatch.StartNew();
            foreach (var a in serial) DestructCollectionBuild.Rebuild(a);
            double one = sw.Elapsed.TotalMilliseconds; sw.Restart();
            DestructCollectionBuild.BuildMany(parallel);
            double many = sw.Elapsed.TotalMilliseconds;
            Debug.Log($"DESTRUCT-BUILDMANY {N} collections: one by one {one:F0} ms, BuildMany {many:F0} ms on {System.Math.Max(1, System.Environment.ProcessorCount - 1)} workers (main {DestructCollectionBuild.LastBatch.mainMs:F0} ms, workers {DestructCollectionBuild.LastBatch.workMs:F0} ms), x{one / System.Math.Max(1, many):F1}");
            for (int i = 0; i < N; i++) AssertSame(serial[i], parallel[i], "collection " + i);
        }
    }
}
