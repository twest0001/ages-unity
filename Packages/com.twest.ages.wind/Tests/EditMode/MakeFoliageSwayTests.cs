// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Wind.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Wind.Tests
{
    /// <summary>Make Foliage Sway on generated plants: finding, sizing, the material copy, virtual geometry, wind and revert.</summary>
    public sealed class MakeFoliageSwayTests
    {
        readonly List<GameObject> _objects = new List<GameObject>();
        readonly List<Object> _temps = new List<Object>();
        readonly List<string> _assets = new List<string>();

        [TearDown]
        public void TearDown()
        {
            foreach (var go in _objects) if (go) Object.DestroyImmediate(go);
            _objects.Clear();
            foreach (var o in _temps) if (o) Object.DestroyImmediate(o);
            _temps.Clear();
            foreach (var path in _assets) AssetDatabase.DeleteAsset(path);
            _assets.Clear();
        }

        static Shader Lit => Shader.Find("Universal Render Pipeline/Lit");

        Material LeafMaterial(string name, bool cutout = true, bool twoSided = true)
        {
            var m = new Material(Lit) { name = name };
            m.SetFloat("_AlphaClip", cutout ? 1 : 0);
            if (cutout) m.EnableKeyword("_ALPHATEST_ON");
            m.SetFloat("_Cull", twoSided ? 0 : 2);
            _temps.Add(m);
            return m;
        }

        /// <summary>A cross of leaf cards, height meters tall, many small triangles.</summary>
        GameObject Plant(string name, float height, params Material[] materials)
        {
            var vertices = new List<Vector3>();
            var triangles = new List<int>();
            for (int card = 0; card < 8; card++)
            {
                var side = Quaternion.Euler(0, card * 45f, 0) * Vector3.right * 0.03f;
                for (int step = 0; step < 4; step++)
                {
                    float y0 = height * step / 4f, y1 = height * (step + 1) / 4f;
                    int i = vertices.Count;
                    vertices.Add(-side + Vector3.up * y0); vertices.Add(side + Vector3.up * y0);
                    vertices.Add(-side + Vector3.up * y1); vertices.Add(side + Vector3.up * y1);
                    triangles.AddRange(new[] { i, i + 2, i + 1, i + 1, i + 2, i + 3 });
                }
            }
            var mesh = new Mesh { name = name + " Mesh" };
            mesh.SetVertices(vertices);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateBounds();
            _temps.Add(mesh);
            var go = new GameObject(name);
            _objects.Add(go);
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterials = materials;
            return go;
        }

        void TrackCreatedAssets(GameObject go)
        {
            foreach (var m in go.GetComponent<MeshRenderer>().sharedMaterials)
            {
                string path = m ? AssetDatabase.GetAssetPath(m) : "";
                if (path.Length > 0 && !_assets.Contains(path)) _assets.Add(path);
            }
        }

        GameObject Primitive(string name, PrimitiveType type, Color color, float scale)
        {
            var go = GameObject.CreatePrimitive(type);
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.name = name;
            go.transform.localScale = Vector3.one * scale;
            var m = LeafMaterial("Neighborhood a1b2c3", cutout: false, twoSided: false);
            m.SetColor("_BaseColor", color);
            go.GetComponent<MeshRenderer>().sharedMaterial = m;
            _objects.Add(go);
            return go;
        }

        [Test]
        public void ALumpyGreenMeshIsACrownWhateverItsNamesAreButGreenWallsAndOtherColorsAreNot()
        {
            var green = new Color(0.2f, 0.5f, 0.15f);
            var named = Primitive("Crown", PrimitiveType.Sphere, green, 2f);
            var unnamed = Primitive("Blob 3", PrimitiveType.Sphere, green, 2f);
            var wall = Primitive("Blob 4", PrimitiveType.Cube, green, 2f);
            var rock = Primitive("Blob 5", PrimitiveType.Sphere, new Color(0.5f, 0.5f, 0.5f), 2f);
            var tiny = Primitive("Blob 6", PrimitiveType.Sphere, green, 0.1f);
            Assert.IsTrue(MakeFoliageSway.CanMake(named), "a generated tree crown named Crown");
            Assert.IsTrue(MakeFoliageSway.CanMake(unnamed), "a green sphere-like mesh");
            Assert.IsFalse(MakeFoliageSway.CanMake(wall), "a green box faces along axes");
            Assert.IsFalse(MakeFoliageSway.CanMake(rock), "a grey lump is a rock");
            Assert.IsFalse(MakeFoliageSway.CanMake(tiny), "too small to be a crown");
        }

        [Test]
        public void PlantsAreFoundByLeafMaterialNameAndGeometryButFencesAndOpaqueMeshesAreNot()
        {
            var leaves = Plant("Vase", 1f, LeafMaterial("Plant Leaves"));
            var ivy = Plant("Wall Thing", 2f, LeafMaterial("Ivy"));
            var cutoutOnly = Plant("Card", 1f, LeafMaterial("Green Stuff"));           // cut out + two-sided + many small triangles
            var fence = Plant("Chain Fence", 1f, LeafMaterial("Chain"));
            var opaque = Plant("Plant Pot", 0.3f, LeafMaterial("Pot", cutout: false, twoSided: false));
            Assert.IsTrue(MakeFoliageSway.CanMake(leaves), "a material named plant");
            Assert.IsTrue(MakeFoliageSway.CanMake(ivy), "a material named ivy");
            Assert.IsTrue(MakeFoliageSway.CanMake(cutoutOnly), "a cut-out two-sided material on leaf-like geometry");
            Assert.IsFalse(MakeFoliageSway.CanMake(fence), "a chain-link fence is not a plant");
            Assert.IsFalse(MakeFoliageSway.CanMake(opaque), "an opaque one-sided pot is not a plant even with plant in the object name");
            var found = MakeFoliageSway.FindPlants();
            CollectionAssert.IsSupersetOf(found, new[] { leaves, ivy, cutoutOnly });
            CollectionAssert.DoesNotContain(found, fence);
            CollectionAssert.DoesNotContain(found, opaque);
        }

        [Test]
        public void SizeAndNamePickTheSwayKind()
        {
            Assert.AreEqual(FoliageSwayKind.Ivy, MakeFoliageSway.PickKind("Ivy_03", new Vector3(1, 1, 1)));
            Assert.AreEqual(FoliageSwayKind.Ivy, MakeFoliageSway.PickKind("Leaves", new Vector3(3, 2.5f, 0.1f)), "tall and flat is a climber");
            Assert.AreEqual(FoliageSwayKind.Potted, MakeFoliageSway.PickKind("Plant", new Vector3(0.6f, 0.8f, 0.6f)));
            Assert.AreEqual(FoliageSwayKind.Shrub, MakeFoliageSway.PickKind("Plant", new Vector3(1.5f, 2.2f, 1.5f)));
            MakeFoliageSway.Settings(FoliageSwayKind.Ivy, 2, out float ivyLean, out _, out float ivyFlutter, out _);
            MakeFoliageSway.Settings(FoliageSwayKind.Potted, 0.8f, out float pottedLean, out _, out float pottedFlutter, out _);
            Assert.Less(ivyLean, pottedLean, "ivy mostly flutters");
            Assert.Greater(ivyFlutter, 0f);
            Assert.Greater(pottedFlutter, 0f);
        }

        [Test]
        public void MakeSwapsLeafMaterialsOnlyKeepsThePotAndRevertPutsEverythingBack()
        {
            var leaf = LeafMaterial("Plant Leaves");
            var pot = LeafMaterial("Pot", cutout: false, twoSided: false);
            var go = Plant("Potted", 0.8f, pot, leaf);
            GameObjectUtility.SetStaticEditorFlags(go, StaticEditorFlags.BatchingStatic | StaticEditorFlags.ContributeGI);
            var options = MakeFoliageSwayOptions.Default;
            options.hookWind = false;
            FoliageSwayResult result;
            try
            {
                result = MakeFoliageSway.Make(go, options);
                TrackCreatedAssets(go);
            }
            finally { TrackCreatedAssets(go); }

            var renderer = go.GetComponent<MeshRenderer>();
            Assert.IsTrue(result.Ok);
            Assert.AreEqual(1, result.materialsSwapped);
            Assert.AreEqual(MakeFoliageSway.ShaderName, renderer.sharedMaterials[1].shader.name);
            Assert.AreSame(pot, renderer.sharedMaterials[0], "the pot keeps its material");
            Assert.AreEqual(1, renderer.sharedMaterials[1].GetFloat("_AlphaClip"), "properties are copied");
            Assert.IsTrue(renderer.sharedMaterials[1].IsKeywordEnabled("_ALPHATEST_ON"), "keywords are copied");
            Assert.IsTrue(AssetDatabase.Contains(renderer.sharedMaterials[1]), "the copy is a saved asset");
            Assert.AreEqual(0, (int)(GameObjectUtility.GetStaticEditorFlags(go) & StaticEditorFlags.BatchingStatic), "batching would merge the plant");
            Assert.AreEqual(FoliageSwayKind.Potted, result.kind);

            var block = new MaterialPropertyBlock();
            renderer.GetPropertyBlock(block);
            Assert.AreEqual(1f / result.sway.height, block.GetVector("_AgesSwayShape").y, 1e-4f, "the plant's height reaches the shader");
            Assert.AreEqual(0.8f, result.sway.height, 0.05f);
            Assert.AreEqual(renderer.bounds.min.y, result.sway.baseY, 1e-4f);

            Assert.AreEqual(1, MakeFoliageSway.Revert(new[] { go }));
            Assert.IsNull(go.GetComponent<AgesFoliageSway>());
            Assert.AreSame(leaf, renderer.sharedMaterials[1]);
            Assert.AreSame(pot, renderer.sharedMaterials[0]);
            Assert.AreNotEqual(0, (int)(GameObjectUtility.GetStaticEditorFlags(go) & StaticEditorFlags.BatchingStatic), "static flags are back");
        }

        [Test]
        public void ASecondRunSkipsAPlantThatAlreadySways()
        {
            var go = Plant("Plant", 1f, LeafMaterial("Plant Leaves"));
            var options = MakeFoliageSwayOptions.Default;
            options.hookWind = false;
            var report = MakeFoliageSway.MakeAll(new[] { go }, options);
            TrackCreatedAssets(go);
            Assert.AreEqual(1, report.Made);
            Assert.IsFalse(MakeFoliageSway.CanMake(go));
            Assert.IsFalse(MakeFoliageSway.FindPlants().Contains(go));
            StringAssert.Contains("GPU vertex shader", report.Summary());
            StringAssert.Contains("Bone wind was not used", report.Summary());
        }

        [Test]
        public void VirtualGeometryStepsAsideForAPlantItDrawsAndComesBackOnRevert()
        {
            var vgType = Type.GetType("VirtualGeometry.VirtualGeometryRenderer, VirtualGeometry.Runtime");
            if (vgType == null) Assert.Ignore("the virtual geometry package is not installed");
            var go = Plant("Plant", 1f, LeafMaterial("Plant Leaves"));
            var vg = (Behaviour)go.AddComponent(vgType);
            go.GetComponent<MeshRenderer>().enabled = false; // what virtual geometry does to the ordinary mesh while it draws
            var options = MakeFoliageSwayOptions.Default;
            options.hookWind = false;
            var report = MakeFoliageSway.MakeAll(new[] { go }, options);
            TrackCreatedAssets(go);
            Assert.AreEqual(1, report.LeftVirtualGeometry);
            Assert.IsFalse(vg.enabled, "virtual geometry cannot bend, so it stops drawing the plant");
            Assert.IsTrue(go.GetComponent<MeshRenderer>().enabled, "the ordinary mesh draws instead");
            StringAssert.Contains("virtual geometry", report.Summary());
            MakeFoliageSway.Revert(new[] { go });
            Assert.IsTrue(vg.enabled, "revert gives the plant back to virtual geometry");
        }

        [Test]
        public void TheSceneWindIsTheStrongerOfTheClothWindAndTheWindWorld()
        {
            Assert.AreEqual(Vector3.zero, AgesFoliageSway.SampleWind(Vector3.zero, 0f), "no wind in an empty scene");
            var clothType = Type.GetType("Ages.Cloth.AgesClothWind, Ages.Cloth");
            if (clothType == null) Assert.Ignore("the cloth package is not installed");
            var go = new GameObject("Cloth Wind", clothType);
            _objects.Add(go);
            clothType.GetField("speed").SetValue(go.GetComponent(clothType), 6f);
            clothType.GetField("gustStrength").SetValue(go.GetComponent(clothType), 0f);
            go.transform.rotation = Quaternion.LookRotation(Vector3.right);
            var wind = AgesFoliageSway.SampleWind(Vector3.up, 0f);
            Assert.AreEqual(6f, wind.magnitude, 0.01f, "the plants feel the wind that moves the cloth");
            Assert.Greater(wind.x, 5.9f);
            Assert.IsTrue(MakeFoliageSway.SceneHasWind());
        }

        [Test]
        public void TheSwayShaderCompilesForEveryPass()
        {
            var shader = Shader.Find(MakeFoliageSway.ShaderName);
            Assert.IsNotNull(shader, "shader found");
            Assert.IsTrue(shader.isSupported);
            Assert.AreEqual(0, ShaderUtil.GetShaderMessageCount(shader), "no shader messages: " + (ShaderUtil.GetShaderMessageCount(shader) > 0 ? ShaderUtil.GetShaderMessages(shader)[0].message : ""));
            Assert.GreaterOrEqual(shader.passCount, 5, "forward, GBuffer, shadow, depth and depth-normals passes");
        }
    }
}
