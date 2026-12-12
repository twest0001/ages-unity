// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Stream.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Ages.Stream.Tests
{
    public sealed class SplitterTests
    {
        const string Folder = "Assets/__AgesStreamTests";
        const string Out = Folder + "/Out";

        SceneAsset _source;
        StreamingSettings _settings;

        [OneTimeSetUp]
        public void SetUp()
        {
            AssetDatabase.DeleteAsset(Folder);
            AssetDatabase.CreateFolder("Assets", "__AgesStreamTests");

            var night = ScriptableObject.CreateInstance<StreamLayer>();
            night.layerName = "Night";
            AssetDatabase.CreateAsset(night, Folder + "/Night.asset");

            _settings = ScriptableObject.CreateInstance<StreamingSettings>();
            _settings.grids = new List<GridSettings>
            {
                new GridSettings { name = "Main", cellSize = 32, loadingRange = 64 },
                new GridSettings { name = "Far", cellSize = 128, loadingRange = 256, isProxyGrid = true, proxySourceGrid = 0 },
            };
            _settings.proxyLayers = new List<ProxyLayerSettings> { new ProxyLayerSettings { name = "Proxy", grid = 1 } };
            _settings.outputFolder = Out;
            AssetDatabase.CreateAsset(_settings, Folder + "/Settings.asset");

            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            for (int i = 0; i < 12; i++) Cube($"Cube{i}", new Vector3(i * 40, 0, (i % 3) * 40), 4);
            var a = Cube("JointA", new Vector3(5, 0, 200), 4);
            var b = Cube("JointB", new Vector3(300, 0, 200), 4);
            b.AddComponent<Rigidbody>();
            a.AddComponent<FixedJoint>().connectedBody = b.GetComponent<Rigidbody>();
            var folder = new GameObject("Group");
            var nested = Cube("Nested", new Vector3(-70, 0, 0), 4);
            nested.AddComponent<StreamUnit>();
            nested.transform.SetParent(folder.transform, true);
            Cube("Dark", new Vector3(10, 0, 10), 4).AddComponent<StreamLayerMember>().layers.Add(night);
            new GameObject("Eye").AddComponent<Camera>();
            new GameObject("Sun").AddComponent<Light>().type = LightType.Directional;
            Assert.IsTrue(EditorSceneManager.SaveScene(scene, Folder + "/Source.unity"));
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            _source = AssetDatabase.LoadAssetAtPath<SceneAsset>(Folder + "/Source.unity");
        }

        static GameObject Cube(string name, Vector3 at, float size)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.position = at;
            go.transform.localScale = Vector3.one * size;
            return go;
        }

        [OneTimeTearDown]
        public void TearDown()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            AssetDatabase.DeleteAsset(Folder);
        }

        SplitResult Split()
        {
            var result = SceneSplitter.Split(_source, _settings, new SplitOptions { backend = new ManagedSplitBackend() });
            Assert.IsTrue(result.success, string.Join("\n", result.issues.Select(i => i.Message)));
            return result;
        }

        /// <summary>Object names per cell scene (and the persistent scene).</summary>
        static Dictionary<string, List<string>> Contents(SplitResult r)
        {
            var map = new Dictionary<string, List<string>>();
            foreach (var path in r.layout.cells.Select(c => c.scenePath).Append(r.persistentScenePath))
            {
                var scene = EditorSceneManager.OpenScene(path, OpenSceneMode.Additive);
                var roots = scene.GetRootGameObjects();
                if (path != r.persistentScenePath)
                {
                    Assert.AreEqual(1, roots.Length, path);
                    Assert.AreEqual(CellLoaderBase.RootName, roots[0].name);
                    Assert.IsFalse(roots[0].activeSelf, path + " root must be saved inactive");
                    map[path] = roots[0].transform.Cast<Transform>().Where(t => !t.TryGetComponent<StreamProxy>(out _)).Select(t => t.name).ToList();
                }
                else map[path] = roots.Select(g => g.name).ToList();
                EditorSceneManager.CloseScene(scene, true);
            }
            return map;
        }

        static Dictionary<string, string> FileHashes() =>
            Directory.GetFiles(Out, "*", SearchOption.AllDirectories).Where(f => !f.EndsWith(".meta"))
                .ToDictionary(f => f, f => Hash128.Compute(File.ReadAllText(f)).ToString());

        [Test]
        public void EveryUnitLandsInExactlyOneScene()
        {
            var r = Split();
            var contents = Contents(r);
            var names = contents.Values.SelectMany(v => v).ToList();
            var expected = Enumerable.Range(0, 12).Select(i => $"Cube{i}")
                .Concat(new[] { "JointA", "JointB", "Nested", "Dark", "Eye", "Sun" }).ToList();
            foreach (string name in expected) Assert.AreEqual(1, names.Count(x => x == name), name);
            Assert.IsFalse(names.Contains("Group"), "an organisational folder disappears");

            var persistent = contents[r.persistentScenePath];
            CollectionAssert.IsSupersetOf(persistent, new[] { "Eye", "Sun", "Streaming World" });
            var joint = contents.Single(kv => kv.Value.Contains("JointA"));
            CollectionAssert.Contains(joint.Value, "JointB", "referenced units share a cell");

            var night = r.layout.cells.Single(c => contents[c.scenePath].Contains("Dark"));
            Assert.AreEqual(1, night.layers.Length);
            Assert.AreEqual("Night", r.layout.layers[night.layers[0]].layerName);

            var scene = EditorSceneManager.OpenScene(r.persistentScenePath, OpenSceneMode.Additive);
            var world = scene.GetRootGameObjects().Select(g => g.GetComponent<StreamingWorld>()).Single(w => w != null);
            Assert.AreEqual(r.layout, world.layout);
            EditorSceneManager.CloseScene(scene, true);
            Debug.Log($"AGES-PASS splitter.units {expected.Count} units, {r.cells} cells, joint pair in one cell");
        }

        [Test]
        public void SplittingAgainChangesNothing()
        {
            Split();
            var before = FileHashes();
            var again = Split();
            Assert.AreEqual(0, again.scenesWritten, "no scene rewritten");
            CollectionAssert.AreEquivalent(before, FileHashes());
            Debug.Log($"AGES-PASS splitter.rerun {before.Count} files identical");
        }

        [Test]
        public void PreviewWritesNoFiles()
        {
            Split();
            var before = FileHashes();
            var preview = SceneSplitter.Preview(_source, _settings, new SplitOptions { backend = new ManagedSplitBackend() });
            Assert.IsTrue(preview.success);
            Assert.Greater(preview.layout.cells.Count, 0);
            CollectionAssert.AreEquivalent(before, FileHashes());
            Object.DestroyImmediate(preview.layout);
            Debug.Log("AGES-PASS splitter.preview");
        }

        [Test]
        public void ProxiesBakeIntoTheirCellsAndRebakeIsStable()
        {
            var r = Split();
            var first = ProxyBaker.Build(r.layout);
            Assert.IsTrue(first.success, string.Join("\n", first.issues.Select(i => i.Message)));
            Assert.Greater(first.built, 0);
            var proxy = r.layout.proxies[0];
            var scene = EditorSceneManager.OpenScene(r.layout.cells[proxy.proxyCell].scenePath, OpenSceneMode.Additive);
            var held = scene.GetRootGameObjects()[0].GetComponentsInChildren<StreamProxy>(true).Single(p => p.proxyIndex == 0);
            Assert.IsFalse(held.gameObject.activeSelf);
            Assert.IsNull(held.GetComponentInChildren<Collider>(true));
            Assert.IsNotNull(held.GetComponent<MeshFilter>().sharedMesh);
            EditorSceneManager.CloseScene(scene, true);

            var before = FileHashes();
            var again = ProxyBaker.Build(r.layout);
            Assert.AreEqual(0, again.built, "nothing rebuilt");
            Split(); // a re-split keeps the baked proxies
            CollectionAssert.AreEquivalent(before, FileHashes());
            Debug.Log($"AGES-PASS splitter.proxies {first.built} proxies, {first.vertices} vertices, stable on re-run");
        }

        [Test]
        public void LayerCycleHasAFix()
        {
            var a = ScriptableObject.CreateInstance<StreamLayer>();
            var b = ScriptableObject.CreateInstance<StreamLayer>();
            a.layerName = "A";
            b.layerName = "B";
            a.parent = b;
            b.parent = a;
            var issue = StreamingValidation.Layer(a).Single(i => i.Fix != null);
            issue.Fix();
            Assert.IsNull(a.parent);
            Assert.IsEmpty(StreamingValidation.Layer(a));
            Object.DestroyImmediate(a);
            Object.DestroyImmediate(b);
        }
    }
}
