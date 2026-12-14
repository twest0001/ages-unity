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
            foreach (string path in new[] { VGTextureBaker.SetPath, VGProjectSettings.DataFolder + "/VG Texture Set Base Maps.asset",
                VGProjectSettings.DataFolder + "/VG Texture Set Normal Maps.asset", VGProjectSettings.DataFolder + "/VG Texture Set Mask Maps.asset" })
                AssetDatabase.DeleteAsset(path);
            VGTextureBaker.Reset();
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
            go.AddComponent<MeshRenderer>().sharedMaterial = material ?? DefaultMaterial();
            return go;
        }

        // A material asset, so that prefabs saved from the objects keep their reference.
        static Material DefaultMaterial()
        {
            string path = Folder + "/Default.mat";
            var m = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (m != null) return m;
            m = new Material(Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard"));
            AssetDatabase.CreateAsset(m, path);
            return m;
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
        public void Refresh_StillUpdatesObjectsThatTheSizeSettingNowExcludes()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var mat = new Material(DefaultMaterial()) { name = "VGTestRefresh" };
            AssetDatabase.CreateAsset(mat, Folder + "/Refresh.mat");
            var ball = Object("ball", SphereAsset("VGTestRefreshBall", 24, 32), true, mat);
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            var r = ball.GetComponent<VirtualGeometryRenderer>();
            Assert.IsNotNull(r);

            VGProjectSettings.instance.minTriangles = 1000000; // the ball is now "tiny"
            mat.SetColor("_BaseColor", new Color(0.1f, 0.6f, 0.2f, 1f));
            var again = new VGResult();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, again));
            Assert.AreEqual(1, again.updated, "the existing renderer follows its material");
            Assert.AreEqual(0.6f, r.baseColor.g, 0.01f);
        }

        [Test]
        public void SceneConvert_CarriesMaterialTexturesIntoTheTextureSet()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var tex = new Texture2D(8, 8, TextureFormat.RGBA32, false);
            tex.SetPixels32(Enumerable.Repeat(new Color32(200, 40, 20, 255), 64).ToArray());
            tex.Apply();
            System.IO.File.WriteAllBytes(Folder + "/VGTestAlbedo.png", tex.EncodeToPNG());
            AssetDatabase.ImportAsset(Folder + "/VGTestAlbedo.png", ImportAssetOptions.ForceSynchronousImport);
            var albedo = AssetDatabase.LoadAssetAtPath<Texture2D>(Folder + "/VGTestAlbedo.png");
            var mat = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            mat.SetTexture("_BaseMap", albedo);
            mat.SetTextureScale("_BaseMap", new Vector2(2, 3));
            var go = Object("textured", SphereAsset("VGTestTextured", 24, 32));
            go.GetComponent<MeshRenderer>().sharedMaterial = mat;

            VGTextureBaker.Reset();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));

            var r = go.GetComponent<VirtualGeometryRenderer>();
            Assert.GreaterOrEqual(r.baseMapSlice, 0, "the base map gets a slice");
            Assert.AreEqual(-1, r.normalMapSlice);
            Assert.AreEqual(new Vector4(2, 3, 0, 0), r.tilingOffset);
            var set = VGTextureBaker.GetOrCreateSet();
            Assert.IsNotNull(set.baseMaps, "the base map array exists");
            Assert.AreEqual(1, set.baseMaps.depth);
            Assert.AreEqual(0, VGAuto.CountMissingTextures(scene));

            // The texels stay in a binary file, even after a save-all in a project that forces text.
            string arrayPath = AssetDatabase.GetAssetPath(set.baseMaps);
            EditorUtility.SetDirty(set.baseMaps);
            AssetDatabase.SaveAssets();
            var head = new byte[5];
            using (var f = File.OpenRead(arrayPath)) f.Read(head, 0, head.Length);
            Assert.AreNotEqual("%YAML", Encoding.ASCII.GetString(head), "the texture array file is binary");
            AssetDatabase.ImportAsset(arrayPath, ImportAssetOptions.ForceSynchronousImport);
            Assert.IsNotNull(AssetDatabase.LoadAssetAtPath<Texture2DArray>(arrayPath), "the array loads back from its file");

            // Converting again keeps the same slices and changes nothing.
            var again = new VGResult();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, again));
            Assert.AreEqual(0, again.updated);
            Assert.AreEqual(r.baseMapSlice, go.GetComponent<VirtualGeometryRenderer>().baseMapSlice);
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

        static void LateUpdateOf(VirtualGeometryRenderer r) =>
            typeof(VirtualGeometryRenderer).GetMethod("LateUpdate", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).Invoke(r, null);

        // A static object with a two-level LOD group; both levels are above the triangle threshold.
        static (GameObject root, GameObject lod0, GameObject lod1, LODGroup group) LodObject(string name)
        {
            var root = new GameObject(name) { isStatic = true };
            var lod0 = Object(name + " LOD0", SphereAsset(name + "Lod0", 24, 32));
            var lod1 = Object(name + " LOD1", SphereAsset(name + "Lod1", 12, 16));
            lod0.transform.SetParent(root.transform, false);
            lod1.transform.SetParent(root.transform, false);
            var group = root.AddComponent<LODGroup>();
            group.SetLODs(new[]
            {
                new LOD(0.3f, new Renderer[] { lod0.GetComponent<MeshRenderer>() }),
                new LOD(0.05f, new Renderer[] { lod1.GetComponent<MeshRenderer>() }),
            });
            return (root, lod0, lod1, group);
        }

        [Test]
        public void LodGroup_OnlyTheFirstLevelIsConverted()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var o = LodObject("VGTestLodConvert");
            var result = new VGResult();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, result));

            var r = o.lod0.GetComponent<VirtualGeometryRenderer>();
            Assert.IsNotNull(r, "the first level gets virtual geometry");
            Assert.AreEqual(o.group, r.fallbackLodGroup, "the group is the fallback");
            Assert.IsNull(o.lod1.GetComponent<VirtualGeometryRenderer>(), "lower levels are replaced, not converted");
            Assert.AreEqual(1, result.skipped[VGSkip.LowerLod]);
            Assert.AreEqual(1, result.added);

            // A lower level converted by an older version is cleaned up by the next conversion.
            var stale = o.lod1.AddComponent<VirtualGeometryRenderer>();
            stale.mesh = r.mesh;
            stale.fallbackRenderer = o.lod1.GetComponent<MeshRenderer>();
            var again = new VGResult();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, again));
            Assert.IsNull(o.lod1.GetComponent<VirtualGeometryRenderer>());
            Assert.AreEqual(1, again.removed);
        }

        [Test]
        public void LodGroup_IsHeldAtItsFirstLevelOnlyWhileVirtualGeometryDraws()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var o = LodObject("VGTestLodFallback");
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            var r = o.lod0.GetComponent<VirtualGeometryRenderer>();
            var mr = o.lod0.GetComponent<MeshRenderer>();
            bool saved = VGScene.Enabled;
            try
            {
                VGScene.Enabled = true;
                LateUpdateOf(r);
                Assert.AreEqual(1, VGLodGroupHides.Count(o.group), "VG draws: the group is held");
                Assert.IsTrue(mr.forceRenderingOff, "the converted mesh is hidden");
                Assert.IsTrue(mr.enabled, "its enabled flag stays the game's");

                VGScene.Enabled = false; // compare toggle, or a GPU without 64-bit atomics
                LateUpdateOf(r);
                Assert.AreEqual(0, VGLodGroupHides.Count(o.group), "VG off: the group switches levels again");
                Assert.IsFalse(mr.forceRenderingOff);

                VGScene.Enabled = true;
                LateUpdateOf(r);
                r.enabled = false;
                Assert.AreEqual(0, VGLodGroupHides.Count(o.group), "a disabled VG renderer gives the group back");
                Assert.IsFalse(mr.forceRenderingOff);
            }
            finally { VGScene.Enabled = saved; }
        }

        [Test]
        public void NearFallback_OrdinaryRendererDrawsInsideTheDistance()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var go = Object("ok", SphereAsset("VGTestNear", 24, 32));
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            var r = go.GetComponent<VirtualGeometryRenderer>();
            var mr = go.GetComponent<MeshRenderer>();
            var viewer = new GameObject("viewer").transform;
            bool saved = VGScene.Enabled;
            try
            {
                VGScene.Enabled = true;
                VirtualGeometryRenderer.nearViewer = viewer;
                r.nearFallbackDistance = 20f;
                viewer.position = new Vector3(0, 0, 100);
                LateUpdateOf(r);
                int far = VGScene.RegisteredCount;
                Assert.IsFalse(r.IsNear);
                Assert.IsTrue(mr.forceRenderingOff, "far away virtual geometry draws");

                viewer.position = new Vector3(0, 0, 10);
                LateUpdateOf(r);
                Assert.IsTrue(r.IsNear);
                Assert.IsFalse(mr.forceRenderingOff, "close up the ordinary renderer draws");
                Assert.AreEqual(far - 1, VGScene.RegisteredCount, "and the instance is gone");

                viewer.position = new Vector3(0, 0, 21);   // inside the hysteresis band: stays near
                LateUpdateOf(r);
                Assert.IsTrue(r.IsNear);

                viewer.position = new Vector3(0, 0, 40);
                LateUpdateOf(r);
                Assert.IsFalse(r.IsNear);
                Assert.IsTrue(mr.forceRenderingOff);
                Assert.AreEqual(far, VGScene.RegisteredCount, "back to virtual geometry");
            }
            finally
            {
                VGScene.Enabled = saved;
                VirtualGeometryRenderer.nearViewer = null;
                UnityEngine.Object.DestroyImmediate(viewer.gameObject);
            }
        }

        [Test]
        public void GameHidesTheObjectThroughItsOrdinaryRenderer()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var go = Object("ok", SphereAsset("VGTestHide", 24, 32));
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            var r = go.GetComponent<VirtualGeometryRenderer>();
            var mr = go.GetComponent<MeshRenderer>();
            bool saved = VGScene.Enabled;
            try
            {
                VGScene.Enabled = true;
                LateUpdateOf(r);
                int shown = VGScene.RegisteredCount;

                mr.enabled = false; // the game hides the object
                LateUpdateOf(r);
                Assert.AreEqual(shown - 1, VGScene.RegisteredCount, "hidden: no instance");
                Assert.IsTrue(mr.forceRenderingOff, "and no ordinary mesh either");

                mr.enabled = true;
                LateUpdateOf(r);
                Assert.AreEqual(shown, VGScene.RegisteredCount, "shown again");
            }
            finally { VGScene.Enabled = saved; }
        }

        [Test]
        public void OldSavedFallbackIsSwitchedBackOn()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var go = Object("ok", SphereAsset("VGTestMigrate", 24, 32));
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            var r = go.GetComponent<VirtualGeometryRenderer>();
            var mr = go.GetComponent<MeshRenderer>();
            // As 0.1.0 left it in saved scenes: the version field missing (0) and the ordinary renderer switched off.
            // The renderer goes off first: writing the field may reload the component, which already runs the migration.
            r.enabled = false;
            mr.enabled = false;
            var so = new SerializedObject(r);
            so.FindProperty("m_FallbackVersion").intValue = 0;
            so.ApplyModifiedPropertiesWithoutUndo();
            r.enabled = true;
            Assert.IsTrue(mr.enabled, "the old flag is not taken as the game hiding the object");
        }

        [Test]
        public void Remove_DeletesGeneratedRenderersAndShowsMeshAgain()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var go = Object("ok", SphereAsset("VGTestRemove", 24, 32));
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            go.GetComponent<MeshRenderer>().enabled = false; // as 0.1.0 saved it while VG was on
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

        // A sphere whose upper half is submesh 0 and lower half submesh 1.
        static Mesh TwoSubmeshSphereAsset(string name)
        {
            var m = BuildSphere(name, 24, 32);
            var all = m.triangles;
            var top = new System.Collections.Generic.List<int>();
            var bottom = new System.Collections.Generic.List<int>();
            var v = m.vertices;
            for (int i = 0; i < all.Length; i += 3)
            {
                float y = (v[all[i]].y + v[all[i + 1]].y + v[all[i + 2]].y) / 3f;
                (y >= 0 ? top : bottom).AddRange(new[] { all[i], all[i + 1], all[i + 2] });
            }
            m.subMeshCount = 2;
            m.SetTriangles(top, 0);
            m.SetTriangles(bottom, 1);
            AssetDatabase.CreateAsset(m, $"{Folder}/{name}.asset");
            return m;
        }

        static Material Lit(Color c)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard"));
            if (m.HasProperty("_BaseColor")) m.SetColor("_BaseColor", c);
            return m;
        }

        [Test]
        public void MultiMaterial_MeshGetsOneMaterialPerSlot()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var go = Object("two", TwoSubmeshSphereAsset("VGTestTwo"));
            go.GetComponent<MeshRenderer>().sharedMaterials = new[] { Lit(Color.red), Lit(Color.blue) };
            VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
            var r = go.GetComponent<VirtualGeometryRenderer>();
            Assert.IsNotNull(r);
            Assert.AreEqual(2, r.mesh.materialSlotCount);
            Assert.AreEqual(1, r.slotMaterials.Length);
            Assert.AreEqual(Color.red, r.baseColor);
            Assert.AreEqual(Color.blue, r.slotMaterials[0].baseColor);
        }

        [Test]
        public void SkippedObjectsAreListedWithReasons()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var mesh = SphereAsset("VGTestWhy", 24, 32);
            var moving = Object("moving", mesh, isStatic: false);
            var clip = Lit(Color.white);
            clip.SetFloat("_AlphaClip", 1f);
            var cut = Object("cut", mesh, true, clip);
            var result = new VGResult();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, result));
            Assert.IsTrue(result.details.Any(d => d.obj == moving && d.why == VGSkip.NotStatic));
            Assert.IsTrue(result.details.Any(d => d.obj == cut && d.why == VGSkip.AlphaTested));
            StringAssert.Contains("Static", VGResult.Explain(VGSkip.NotStatic));
        }

        static string MakePrefab(string name, GameObject source)
        {
            string path = $"{Folder}/{name}.prefab";
            PrefabUtility.SaveAsPrefabAsset(source, path);
            UnityEngine.Object.DestroyImmediate(source);
            return path;
        }

        [Test]
        public void Prefabs_NestedAndVariantsGetRenderersOnTheirOwnObjects()
        {
            var mesh = SphereAsset("VGTestPrefab", 24, 32);
            string inner = MakePrefab("VGTestInner", Object("inner", mesh));
            var outerRoot = new GameObject("outer") { isStatic = true };
            var nested = (GameObject)PrefabUtility.InstantiatePrefab(AssetDatabase.LoadAssetAtPath<GameObject>(inner), outerRoot.transform);
            var own = Object("own", mesh);
            own.transform.SetParent(outerRoot.transform);
            string outer = MakePrefab("VGTestOuter", outerRoot);
            var variantSource = (GameObject)PrefabUtility.InstantiatePrefab(AssetDatabase.LoadAssetAtPath<GameObject>(inner));
            string variant = PrefabUtility.SaveAsPrefabAsset(variantSource, $"{Folder}/VGTestVariant.prefab") != null ? $"{Folder}/VGTestVariant.prefab" : null;
            UnityEngine.Object.DestroyImmediate(variantSource);

            var result = new VGResult();
            var paths = new System.Collections.Generic.List<string> { outer, inner, variant };
            VGJobs.RunNow(VGAuto.ForEachProjectPrefab(true, result, null, paths));

            Assert.IsNotNull(AssetDatabase.LoadAssetAtPath<GameObject>(inner).GetComponent<VirtualGeometryRenderer>(), "the inner prefab has its renderer");
            var o = AssetDatabase.LoadAssetAtPath<GameObject>(outer);
            Assert.AreEqual(2, o.GetComponentsInChildren<VirtualGeometryRenderer>(true).Length, "own object plus the nested prefab's");
            Assert.IsNotNull(AssetDatabase.LoadAssetAtPath<GameObject>(variant).GetComponent<VirtualGeometryRenderer>(), "the variant inherits it");
            Assert.AreEqual(2, result.added, "one renderer per object that the prefab itself owns: inner, and the own child of outer");
            Assert.IsTrue(AssetDatabase.GetAssetPath(o.GetComponentInChildren<VirtualGeometryRenderer>().mesh).StartsWith(VGProjectSettings.DataFolder));

            // An instance in a scene needs nothing: the prefab already has the renderers.
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var instance = (GameObject)PrefabUtility.InstantiatePrefab(o);
            var again = new VGResult();
            VGJobs.RunNow(VGAuto.ConvertScene(scene, again));
            Assert.AreEqual(0, again.added);
            Assert.AreEqual(2, instance.GetComponentsInChildren<VirtualGeometryRenderer>(true).Length);

            // Removing from the project takes them out of the prefabs again.
            var removed = new VGResult();
            VGJobs.RunNow(VGAuto.ForEachProjectPrefab(false, removed, null, paths));
            Assert.AreEqual(0, AssetDatabase.LoadAssetAtPath<GameObject>(outer).GetComponentsInChildren<VirtualGeometryRenderer>(true).Length);
        }

        [Test]
        public void SceneInstancesOfPrefabs_GetOverridesOnlyWhenAllowed()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            string prefab = MakePrefab("VGTestPlain", Object("plain", SphereAsset("VGTestOverride", 24, 32)));
            var instance = (GameObject)PrefabUtility.InstantiatePrefab(AssetDatabase.LoadAssetAtPath<GameObject>(prefab));
            var s = VGProjectSettings.instance;
            try
            {
                s.overridePrefabInstances = false;
                var result = new VGResult();
                VGJobs.RunNow(VGAuto.ConvertScene(scene, result));
                Assert.IsNull(instance.GetComponent<VirtualGeometryRenderer>());
                Assert.IsTrue(result.details.Any(d => d.why == VGSkip.PrefabInstance));

                s.overridePrefabInstances = true;
                VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult()));
                Assert.IsNotNull(instance.GetComponent<VirtualGeometryRenderer>());
                Assert.IsTrue(PrefabUtility.IsAddedComponentOverride(instance.GetComponent<VirtualGeometryRenderer>()), "recorded as a prefab override");
                Assert.IsNull(AssetDatabase.LoadAssetAtPath<GameObject>(prefab).GetComponent<VirtualGeometryRenderer>(), "the prefab asset is untouched");
                Assert.AreEqual(1, VGAuto.RemoveFromScene(scene));
            }
            finally { s.overridePrefabInstances = false; }
        }
    }
}
