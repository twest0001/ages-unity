// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering.Universal;
using UnityEngine.SceneManagement;
using VirtualGeometry.EditorTools;

namespace VirtualGeometry.Tests
{
    /// <summary>Automatic setup: scene conversion, reimport rebuild, removal, stale data, renderer feature.</summary>
    public sealed class VGAutoTests
    {
        const string Folder = "Assets/AGES/VGTests";
        int _savedMin;
        bool _savedStatic;
        string _modelPath;

        [SetUp]
        public void SetUp()
        {
            var s = VGProjectSettings.instance;
            _savedMin = s.minTriangles;
            _savedStatic = s.staticOnly;
            s.minTriangles = 200;
            s.staticOnly = true;
            Ages.EditorKit.AgesPaths.Ensure(Folder);
            _modelPath = Folder + "/VGTestBall.obj";
        }

        [TearDown]
        public void TearDown()
        {
            var s = VGProjectSettings.instance;
            s.minTriangles = _savedMin;
            s.staticOnly = _savedStatic;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            foreach (string guid in AssetDatabase.FindAssets("t:VGMeshAsset", new[] { VGProjectSettings.DataFolder }))
                if (AssetDatabase.GUIDToAssetPath(guid).Contains("VGTest")) AssetDatabase.DeleteAsset(AssetDatabase.GUIDToAssetPath(guid));
            AssetDatabase.DeleteAsset(Folder);
        }

        // A latitude/longitude sphere with about rings*segments*2 triangles, as a mesh asset.
        static Mesh SphereAsset(string name, int rings, int segments)
        {
            var mesh = BuildSphere(name, rings, segments);
            AssetDatabase.CreateAsset(mesh, $"{Folder}/{name}.asset");
            return mesh;
        }

        static Mesh BuildSphere(string name, int rings, int segments)
        {
            var v = new System.Collections.Generic.List<Vector3>();
            var t = new System.Collections.Generic.List<int>();
            for (int r = 0; r <= rings; r++)
                for (int s = 0; s <= segments; s++)
                {
                    float a = Mathf.PI * r / rings, b = 2 * Mathf.PI * s / segments;
                    v.Add(new Vector3(Mathf.Sin(a) * Mathf.Cos(b), Mathf.Cos(a), Mathf.Sin(a) * Mathf.Sin(b)));
                }
            for (int r = 0; r < rings; r++)
                for (int s = 0; s < segments; s++)
                {
                    int i = r * (segments + 1) + s, j = i + segments + 1;
                    t.AddRange(new[] { i, j, i + 1, i + 1, j, j + 1 });
                }
            var m = new Mesh { name = name, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
            m.SetVertices(v);
            m.SetNormals(v);
            m.SetTriangles(t, 0);
            return m;
        }

        static GameObject Object(string name, Mesh mesh, bool isStatic = true, Material material = null)
        {
            var go = new GameObject(name) { isStatic = isStatic };
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterial = material ?? new Material(Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard"));
            return go;
        }

        static void WriteObj(string path, int rings, int segments)
        {
            var m = BuildSphere("ball", rings, segments);
            var sb = new StringBuilder("o VGTestBall\n");
            foreach (var p in m.vertices) sb.AppendFormat(CultureInfo.InvariantCulture, "v {0} {1} {2}\n", p.x, p.y, p.z);
            var idx = m.triangles;
            for (int i = 0; i < idx.Length; i += 3) sb.AppendFormat("f {0} {1} {2}\n", idx[i] + 1, idx[i + 1] + 1, idx[i + 2] + 1);
            File.WriteAllText(path, sb.ToString());
        }

        [Test]
        public void SceneConvert_AddsRenderersToEligibleObjectsOnly()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var big = SphereAsset("VGTestBig", 24, 32);
            var small = SphereAsset("VGTestSmall", 4, 6);
            var ok = Object("ok", big);
            var moving = Object("moving", big, isStatic: false);
            var tiny = Object("tiny", small);
            var skinned = new GameObject("skinned") { isStatic = true };
            skinned.AddComponent<SkinnedMeshRenderer>().sharedMesh = big;
            var loose = Object("loose", BuildSphere("loose", 24, 32)); // a mesh that is not an asset

            var result = new VGResult();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, result));

            var r = ok.GetComponent<VirtualGeometryRenderer>();
            Assert.IsNotNull(r, "eligible object gets a renderer");
            Assert.IsNotNull(r.mesh);
            Assert.AreEqual(ok.GetComponent<MeshRenderer>(), r.fallbackRenderer);
            string path = AssetDatabase.GetAssetPath(r.mesh);
            StringAssert.StartsWith(VGProjectSettings.DataFolder + "/", path, "data goes below the AGES folder");
            Assert.IsFalse(Ages.EditorKit.AgesPaths.IsAtAssetsRoot(path));
            Assert.IsNull(moving.GetComponent<VirtualGeometryRenderer>(), "not static");
            Assert.IsNull(tiny.GetComponent<VirtualGeometryRenderer>(), "below the threshold");
            Assert.IsNull(skinned.GetComponent<VirtualGeometryRenderer>(), "skinned");
            Assert.IsNull(loose.GetComponent<VirtualGeometryRenderer>(), "mesh is not an asset");
            Assert.AreEqual(1, result.added);
            Assert.AreEqual(1, result.built);

            // Converting again changes nothing and builds nothing.
            var again = new VGResult();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, again));
            Assert.AreEqual(0, again.added + again.built + again.rebuilt + again.updated);
        }

        [Test]
        public void SceneConvert_IsOneUndoStep()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var go = Object("ok", SphereAsset("VGTestUndo", 24, 32));
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            Assert.IsNotNull(go.GetComponent<VirtualGeometryRenderer>());
            Undo.PerformUndo();
            Assert.IsNull(go.GetComponent<VirtualGeometryRenderer>());
        }

        [Test]
        public void Remove_DeletesGeneratedRenderersAndShowsMeshAgain()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var go = Object("ok", SphereAsset("VGTestRemove", 24, 32));
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            go.GetComponent<MeshRenderer>().enabled = false; // as the renderer does while VG is on
            Assert.AreEqual(1, VGAuto.RemoveFromScene(scene));
            Assert.IsNull(go.GetComponent<VirtualGeometryRenderer>());
            Assert.IsTrue(go.GetComponent<MeshRenderer>().enabled);
            Assert.GreaterOrEqual(VGAuto.RemoveProjectData(), 1);
            Assert.IsFalse(Directory.EnumerateFiles(VGProjectSettings.DataFolder, "VGTestRemove*.vgeo").Any());
        }

        [Test]
        public void HandMadeRenderersAreLeftAlone()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var mesh = SphereAsset("VGTestHand", 24, 32);
            var go = Object("hand", mesh);
            var own = VGAuto.EnsureData(mesh);
            string copy = Folder + "/Hand.vgeo";
            Assert.IsTrue(AssetDatabase.CopyAsset(AssetDatabase.GetAssetPath(own), copy));
            go.AddComponent<VirtualGeometryRenderer>().mesh = AssetDatabase.LoadAssetAtPath<VGMeshAsset>(copy);
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            Assert.AreEqual(copy, AssetDatabase.GetAssetPath(go.GetComponent<VirtualGeometryRenderer>().mesh));
            Assert.AreEqual(0, VGAuto.RemoveFromScene(scene));
            Assert.IsNotNull(go.GetComponent<VirtualGeometryRenderer>());
        }

        [Test]
        public void Reimport_RebuildsDataOfFlaggedModel()
        {
            WriteObj(_modelPath, 16, 24);
            AssetDatabase.ImportAsset(_modelPath, ImportAssetOptions.ForceUpdate);
            Assert.IsFalse(VGAuto.MeshesOfModel(_modelPath).Any(VGAuto.HasData), "no data before the flag is set");

            VGImportFlag.SetAndReimport(_modelPath, true);
            Assert.IsTrue(VGImportFlag.IsEnabled(_modelPath));
            VGAuto.RefreshQueued();
            var mesh = VGAuto.MeshesOfModel(_modelPath).Single();
            Assert.IsTrue(VGAuto.HasData(mesh), "flagging a model builds its data");
            Assert.IsFalse(VGAuto.IsStale(mesh));
            var first = AssetDatabase.LoadAssetAtPath<VGMeshAsset>(VGAuto.DataPath(mesh));
            int clusters = first.clusters.Length;

            // The model changes: its data is stale until the reimport rebuilds it.
            WriteObj(_modelPath, 40, 60);
            AssetDatabase.ImportAsset(_modelPath, ImportAssetOptions.ForceUpdate);
            mesh = VGAuto.MeshesOfModel(_modelPath).Single();
            Assert.IsTrue(VGAuto.IsStale(mesh), "stale after the model changed");
            VGAuto.RefreshQueued();
            Assert.IsFalse(VGAuto.IsStale(mesh), "rebuilt after reimport");
            var rebuilt = AssetDatabase.LoadAssetAtPath<VGMeshAsset>(VGAuto.DataPath(mesh));
            Assert.Greater(rebuilt.clusters.Length, clusters, "the denser model has more clusters");
            Assert.AreSame(first.GetType(), rebuilt.GetType());

            // Turning the flag off keeps the data fresh but builds nothing new.
            VGImportFlag.SetAndReimport(_modelPath, false);
            Assert.IsFalse(VGImportFlag.IsEnabled(_modelPath));
            AssetDatabase.DeleteAsset(VGAuto.DataPath(mesh));
        }

        [Test]
        public void Stale_RenderersAreRebuiltInPlace()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            WriteObj(_modelPath, 16, 24);
            AssetDatabase.ImportAsset(_modelPath, ImportAssetOptions.ForceUpdate);
            var go = Object("model", VGAuto.MeshesOfModel(_modelPath).Single());
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            var data = go.GetComponent<VirtualGeometryRenderer>().mesh;
            Assert.AreEqual(0, VGAuto.CountStale(scene));

            WriteObj(_modelPath, 40, 60);
            AssetDatabase.ImportAsset(_modelPath, ImportAssetOptions.ForceUpdate);
            Assert.AreEqual(1, VGAuto.CountStale(scene));
            Assert.AreEqual(1, VGAuto.RebuildStale(scene));
            Assert.AreEqual(0, VGAuto.CountStale(scene));
            Assert.AreEqual(data, go.GetComponent<VirtualGeometryRenderer>().mesh, "the same data asset is updated, so references hold");
        }

        [Test]
        public void ProjectDefault_FlagsNewModels()
        {
            var s = VGProjectSettings.instance;
            bool saved = s.enableOnNewImports;
            try
            {
                s.enableOnNewImports = true;
                AssetDatabase.DeleteAsset(_modelPath);
                WriteObj(_modelPath, 8, 12);
                AssetDatabase.ImportAsset(_modelPath, ImportAssetOptions.ForceUpdate);
                Assert.IsTrue(VGImportFlag.IsEnabled(_modelPath));
            }
            finally { s.enableOnNewImports = saved; }
        }

        [Test]
        public void Feature_IsAddedOnceToARendererAsset()
        {
            var data = ScriptableObject.CreateInstance<UniversalRendererData>();
            AssetDatabase.CreateAsset(data, Folder + "/TestRenderer.asset");
            Assert.IsTrue(VGFeatureSetup.Install(data));
            Assert.IsTrue(VGFeatureSetup.Install(data));
            Assert.AreEqual(1, data.rendererFeatures.OfType<VirtualGeometryRendererFeature>().Count());
            Assert.IsTrue(VGFeatureSetup.FeatureOf(data).isActive);
        }
    }
}
