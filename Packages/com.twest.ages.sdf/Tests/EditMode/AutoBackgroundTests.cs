// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using Ages.EditorKit;
using Ages.Sdf.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.Sdf.Tests
{
    /// <summary>
    /// Ticking Static on many objects must return at once; the occluders, the distance field assets and the bakes
    /// follow in the background, one field per mesh shape, written in small time slices.
    /// </summary>
    public sealed class AutoBackgroundTests
    {
        const string Folder = "Assets/AgesSdfAutoTest";
        const int Objects = 200, Shapes = 10, Copies = 5; // 10 shapes x 5 copies of the mesh = 50 mesh assets, 200 objects

        string _oldRoot;
        bool _oldEnabled;
        SdfWorld _world;
        readonly List<GameObject> _objects = new List<GameObject>();

        [SetUp]
        public void SetUp()
        {
            _oldRoot = AgesPaths.Root;
            _oldEnabled = AgesBackground.Enabled;
            AgesPaths.Root = Folder + "/Generated";
            AgesBackground.Enabled = true;
            SdfAutoOccluders.Queue.Cancel();
            SdfBaker.CancelAll();
            AssetDatabase.DeleteAsset(Folder);
            AssetDatabase.CreateFolder("Assets", "AgesSdfAutoTest");
            _world = SdfMenus.EnsureWorld(true);
            _world.AutomaticOccluders = true;
            SdfAutoOccluders.ResetCache();
            var meshes = new List<Mesh>();
            for (int shape = 0; shape < Shapes; shape++)
                for (int copy = 0; copy < Copies; copy++)
                {
                    var mesh = Box(0.3f + shape * 0.05f); // small shapes: the native bake cost grows with size
                    mesh.name = "Shape " + shape; // the copies share name, size and bounds, like copies inside a model
                    if (!AssetDatabase.IsValidFolder($"{Folder}/Copy{copy}")) AssetDatabase.CreateFolder(Folder, "Copy" + copy);
                    AssetDatabase.CreateAsset(mesh, $"{Folder}/Copy{copy}/{mesh.name}.mesh"); // asset name = mesh name, so copies share it
                    meshes.Add(mesh);
                }
            for (int i = 0; i < Objects; i++)
            {
                var go = new GameObject("Object " + i);
                go.AddComponent<MeshFilter>().sharedMesh = meshes[i % meshes.Count];
                go.AddComponent<MeshRenderer>();
                go.transform.position = new Vector3(i % 20 * 3, 0, i / 20 * 3);
                go.isStatic = false;
                _objects.Add(go);
            }
        }

        [TearDown]
        public void TearDown()
        {
            SdfAutoOccluders.Queue.Cancel();
            SdfBaker.CancelAll();
            foreach (var go in _objects) if (go != null) Object.DestroyImmediate(go);
            _objects.Clear();
            if (_world != null) Object.DestroyImmediate(_world.gameObject);
            AgesBackground.Enabled = _oldEnabled;
            AgesPaths.Root = _oldRoot;
            SdfMenus.ReleaseIndex();
            AssetDatabase.DeleteAsset(Folder);
        }

        static Mesh Box(float size)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = Object.Instantiate(go.GetComponent<MeshFilter>().sharedMesh);
            Object.DestroyImmediate(go);
            var v = mesh.vertices;
            for (int i = 0; i < v.Length; i++) v[i] *= size;
            mesh.vertices = v;
            mesh.RecalculateBounds();
            return mesh;
        }

        // What the editor's change events do when Static is ticked on a selection.
        static double ToggleStaticOnAll(List<GameObject> objects)
        {
            var clock = Stopwatch.StartNew();
            foreach (var go in objects)
            {
                go.isStatic = true;
                SdfAutoOccluders.Notify(go);
            }
            return clock.Elapsed.TotalMilliseconds;
        }

        static IEnumerator WaitForBakes(double seconds)
        {
            var clock = Stopwatch.StartNew();
            double next = 10;
            int frames = 0;
            while (SdfBaker.IsBusy && clock.Elapsed.TotalSeconds < seconds)
            {
                yield return null;
                frames++;
                if (clock.Elapsed.TotalSeconds > next)
                {
                    next += 10;
                    Debug.Log($"AGES-TIMING bakes after {clock.Elapsed.TotalSeconds:F0} s: {Assets().Count(a => a.HasData)} of {Assets().Count} done, {frames} frames");
                }
            }
            Debug.Log($"AGES-TIMING bakes finished in {clock.Elapsed.TotalSeconds:F1} s, {frames} frames");
            Assert.IsFalse(SdfBaker.IsBusy, "the bakes finished");
        }

        static List<SdfMeshAsset> Assets() =>
            AssetDatabase.FindAssets("t:" + nameof(SdfMeshAsset), new[] { Folder })
                .Select(g => AssetDatabase.LoadAssetAtPath<SdfMeshAsset>(AssetDatabase.GUIDToAssetPath(g))).ToList();

        [UnityTest, Timeout(1200000)]
        public IEnumerator TickingStaticOnManyObjectsReturnsAtOnceAndBuildsInTheBackground()
        {
            double toggle = ToggleStaticOnAll(_objects);
            Debug.Log($"AGES-TIMING toggle static on {Objects} objects: {toggle:F1} ms");
            Assert.Less(toggle, 200, "toggling Static on the whole batch returns within 200 ms");
            Assert.AreEqual(0, Assets().Count, "nothing is built until edits stop");
            Assert.GreaterOrEqual(SdfAutoOccluders.Queue.Count, Objects); // the objects, plus whatever the editor reported on its own

            // The slices (what the editor does a few milliseconds per update once edits have stopped).
            double worst = 0, total = 0;
            int slices = 0;
            while (SdfAutoOccluders.Queue.Count > 0 && slices < 5000)
            {
                var clock = Stopwatch.StartNew();
                SdfAutoOccluders.Queue.Step(AgesBackground.BudgetMs);
                double ms = clock.Elapsed.TotalMilliseconds;
                worst = System.Math.Max(worst, ms);
                total += ms;
                slices++;
                yield return null; // a frame between slices, like the editor
            }
            Debug.Log($"AGES-TIMING occluders: {slices} slices, worst {worst:F1} ms, total {total:F0} ms");
            Assert.Less(worst, 150, "no slice blocks the editor for long");

            yield return WaitForBakes(600);
            var assets = Assets();
            Assert.AreEqual(Shapes, assets.Count, "one distance field per mesh shape, not per object or per copy of the mesh");
            Assert.IsTrue(assets.All(a => a.HasData), "every field is baked");
            Assert.AreEqual(Objects, Object.FindObjectsByType<SdfOccluder>(FindObjectsInactive.Exclude).Length, "every object has an occluder");
            Assert.IsTrue(_objects.All(o => o.GetComponent<SdfOccluder>().Asset != null && o.GetComponent<SdfOccluder>().Asset.HasData));
            // Objects of the same shape share one asset.
            Assert.AreSame(_objects[0].GetComponent<SdfOccluder>().Asset, _objects[1].GetComponent<SdfOccluder>().Asset, "copies of one shape share the field");
        }

        [UnityTest, Timeout(1200000)]
        public IEnumerator WithAutomaticBuildsOffNothingRunsUntilBuildNow()
        {
            AgesBackground.Enabled = false;
            ToggleStaticOnAll(_objects);
            for (int i = 0; i < 60; i++) yield return null;
            Assert.GreaterOrEqual(SdfAutoOccluders.Queue.Count, Objects, "queued work waits while the switch is off");
            Assert.AreEqual(0, Assets().Count);

            int built = AgesBackground.BuildNow();
            Assert.AreEqual(Objects, built, "Build now adds an occluder to every static mesh");
            yield return WaitForBakes(600);
            Assert.AreEqual(Shapes, Assets().Count);
            Assert.IsTrue(Assets().All(a => a.HasData));
        }

        [Test]
        public void TheSameMeshAssetIsNeverGivenTwoFields()
        {
            var mesh = AssetDatabase.LoadAssetAtPath<Mesh>($"{Folder}/Copy0/Shape 0.mesh");
            var first = SdfMenus.AssetFor(mesh);
            var second = SdfMenus.AssetFor(mesh);
            Assert.AreSame(first, second);
            Assert.AreEqual(1, Assets().Count);
        }
    }
}
