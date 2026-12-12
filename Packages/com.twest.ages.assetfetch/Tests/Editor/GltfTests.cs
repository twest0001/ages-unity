// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using Ages.AssetFetch.EditorTools;
using Ages.Credits.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.Tests
{
    /// <summary>glTF and GLB models go through the glTFast importer and then the same auto setup as FBX.</summary>
    public sealed class GltfTests
    {
        const string Root = "Assets/AGES_GltfTest";

        [SetUp]
        public void SetUp()
        {
            AssetDatabase.DeleteAsset(Root);
            AssetDatabase.CreateFolder("Assets", "AGES_GltfTest");
            LicenceStore.FolderOverride = Root + "/Credits";
            AssetImportService.LibraryRootOverride = Root + "/Library";
            var f = new LicenceFile();
            f.settings.writeRootCredits = false;
            f.settings.scanFolders.Clear();
            LicenceStore.Save(f);
        }

        [TearDown]
        public void TearDown()
        {
            LicenceStore.FolderOverride = null;
            AssetImportService.LibraryRootOverride = null;
            AssetDatabase.DeleteAsset(Root);
        }

        static string Abs(string assetPath) => Path.Combine(Path.GetDirectoryName(Application.dataPath), assetPath);

        static byte[] Png(Color32 c)
        {
            var t = new Texture2D(4, 4, TextureFormat.RGBA32, false, true);
            t.SetPixels32(Enumerable.Repeat(c, 16).ToArray());
            var b = t.EncodeToPNG();
            UnityEngine.Object.DestroyImmediate(t);
            return b;
        }

        static void Pad(List<byte> b, byte fill = 0) { while (b.Count % 4 != 0) b.Add(fill); }

        /// <summary>A box of the given size, centred on the origin, as a GLB with a colour map, a metal-roughness map, a normal map and a material.</summary>
        static byte[] MakeGlb(Vector3 size, string materialJson = null, string materialName = "Crate")
        {
            var pos = new List<float>(); var nor = new List<float>(); var uv = new List<float>(); var idx = new List<ushort>();
            Vector3[] n = { Vector3.right, Vector3.left, Vector3.up, Vector3.down, Vector3.forward, Vector3.back };
            for (int f = 0; f < 6; f++)
            {
                var a = n[f];
                var u = Mathf.Abs(a.y) > 0.5f ? Vector3.right : Vector3.up;
                var v = Vector3.Cross(a, u);
                ushort start = (ushort)(pos.Count / 3);
                foreach (var (su, sv) in new[] { (-1, -1), (1, -1), (1, 1), (-1, 1) })
                {
                    var p = Vector3.Scale(a + u * su + v * sv, size * 0.5f);
                    pos.AddRange(new[] { p.x, p.y, p.z }); nor.AddRange(new[] { a.x, a.y, a.z });
                    uv.AddRange(new float[] { su > 0 ? 1 : 0, sv > 0 ? 1 : 0 });
                }
                bool flip = Vector3.Dot(Vector3.Cross(u, v), a) < 0;
                foreach (int i in flip ? new[] { 0, 2, 1, 0, 3, 2 } : new[] { 0, 1, 2, 0, 2, 3 }) idx.Add((ushort)(start + i));
            }
            var bin = new List<byte>();
            (int off, int len) Add(IEnumerable<byte> bytes) { Pad(bin); int o = bin.Count; bin.AddRange(bytes); return (o, bin.Count - o); }
            var bp = Add(pos.SelectMany(BitConverter.GetBytes));
            var bn = Add(nor.SelectMany(BitConverter.GetBytes));
            var bu = Add(uv.SelectMany(BitConverter.GetBytes));
            var bi = Add(idx.SelectMany(BitConverter.GetBytes));
            var bc = Add(Png(new Color32(200, 120, 60, 255)));
            var bm = Add(Png(new Color32(255, 90, 200, 255))); // G roughness, B metallic
            var bnm = Add(Png(new Color32(128, 128, 255, 255)));
            Pad(bin);

            var min = -size * 0.5f; var max = size * 0.5f;
            string F(float x) => x.ToString("R", CultureInfo.InvariantCulture);
            materialJson = materialJson ?? "\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},\"metallicRoughnessTexture\":{\"index\":1},\"metallicFactor\":1,\"roughnessFactor\":1},\"normalTexture\":{\"index\":2}";
            string json = "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0,\"name\":\"Box\"}]," +
                "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0}]}]," +
                "\"materials\":[{\"name\":\"" + materialName + "\"," + materialJson + "}]," +
                "\"textures\":[{\"source\":0,\"sampler\":0},{\"source\":1,\"sampler\":0},{\"source\":2,\"sampler\":0}],\"samplers\":[{}]," +
                $"\"images\":[{{\"bufferView\":4,\"mimeType\":\"image/png\"}},{{\"bufferView\":5,\"mimeType\":\"image/png\"}},{{\"bufferView\":6,\"mimeType\":\"image/png\"}}]," +
                "\"accessors\":[" +
                $"{{\"bufferView\":0,\"componentType\":5126,\"count\":24,\"type\":\"VEC3\",\"min\":[{F(min.x)},{F(min.y)},{F(min.z)}],\"max\":[{F(max.x)},{F(max.y)},{F(max.z)}]}}," +
                "{\"bufferView\":1,\"componentType\":5126,\"count\":24,\"type\":\"VEC3\"},{\"bufferView\":2,\"componentType\":5126,\"count\":24,\"type\":\"VEC2\"},{\"bufferView\":3,\"componentType\":5123,\"count\":36,\"type\":\"SCALAR\"}]," +
                "\"bufferViews\":[" + string.Join(",", new[] { bp, bn, bu, bi, bc, bm, bnm }.Select(b => $"{{\"buffer\":0,\"byteOffset\":{b.off},\"byteLength\":{b.len}}}")) + "]," +
                $"\"buffers\":[{{\"byteLength\":{bin.Count}}}]}}";
            var jb = new List<byte>(Encoding.UTF8.GetBytes(json)); Pad(jb, 0x20);
            var glb = new List<byte>();
            glb.AddRange(BitConverter.GetBytes(0x46546C67)); glb.AddRange(BitConverter.GetBytes(2));
            glb.AddRange(BitConverter.GetBytes(12 + 8 + jb.Count + 8 + bin.Count));
            glb.AddRange(BitConverter.GetBytes(jb.Count)); glb.AddRange(BitConverter.GetBytes(0x4E4F534A)); glb.AddRange(jb);
            glb.AddRange(BitConverter.GetBytes(bin.Count)); glb.AddRange(BitConverter.GetBytes(0x004E4942)); glb.AddRange(bin);
            return glb.ToArray();
        }

        static SetupResult Run(string name, byte[] glb, Vector3 stated, AssetSetupOptions o = null, params string[] words)
        {
            string folder = Root + "/Library/" + name;
            Directory.CreateDirectory(Abs(folder + "/Source"));
            File.WriteAllBytes(Abs(folder + "/Source/" + name + ".glb"), glb);
            AssetDatabase.Refresh();
            return AssetAutoSetup.Run(new SetupRequest { Folder = folder, Name = name, Options = o ?? new AssetSetupOptions(), StatedSizeMeters = stated, Words = words.ToList(), SourceName = "Test" });
        }

        [Test]
        public void AGlbBecomesAPrefabWithUrpLitMaterialsAndPackedMasks()
        {
            var res = Run("Crate", MakeGlb(new Vector3(0.4f, 0.8f, 0.4f)), Vector3.zero, null, "wood");
            Assert.IsTrue(res.Ok, res.Error + "\n" + string.Join("\n", res.Notes));
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath);
            Assert.NotNull(prefab);
            var inst = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                var r = inst.GetComponentInChildren<Renderer>();
                var mat = r.sharedMaterial;
                Assert.AreEqual("Universal Render Pipeline/Lit", mat.shader.name);
                Assert.NotNull(mat.GetTexture("_BaseMap"), "colour map");
                Assert.NotNull(mat.GetTexture("_BumpMap"), "normal map");
                Assert.NotNull(mat.GetTexture("_MetallicGlossMap"), "metal, occlusion and smoothness packed in one map");
                Assert.AreEqual(mat.GetTexture("_MetallicGlossMap"), mat.GetTexture("_OcclusionMap"));
                Assert.AreEqual(0.4f, res.SizeMeters.x, 0.02f);
                Assert.AreEqual(0.8f, res.SizeMeters.y, 0.02f);
                Assert.AreEqual(0f, r.bounds.min.y, 0.01f, "pivot at the bottom");
                Assert.IsNotNull(inst.GetComponent<Collider>(), "collider");
                Assert.IsNotNull(inst.GetComponent<Rigidbody>(), "mass");
                Assert.AreEqual("Prop", prefab.tag);
            }
            finally { UnityEngine.Object.DestroyImmediate(inst); }
        }

        [Test]
        public void AGlbInCentimetresIsScaledToItsStatedSize()
        {
            var res = Run("Crate", MakeGlb(new Vector3(40f, 80f, 40f)), new Vector3(0.4f, 0.8f, 0.4f), null, "wood");
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(0.8f, res.SizeMeters.y, 0.02f);
            Assert.AreEqual(0.01f, res.ScaleFactor, 1e-4f);
        }

        [Test]
        public void ATwoSidedAlphaCutoutGlbKeepsBothFacesAndTheClip()
        {
            string m = "\"alphaMode\":\"MASK\",\"alphaCutoff\":0.4,\"doubleSided\":true,\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}";
            var res = Run("Leaf", MakeGlb(new Vector3(0.5f, 0.5f, 0.5f), m, "Leaf"), Vector3.zero);
            Assert.IsTrue(res.Ok, res.Error);
            var mat = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath).GetComponentInChildren<Renderer>().sharedMaterial;
            Assert.AreEqual(0f, mat.GetFloat("_Cull"), "two-sided");
            Assert.AreEqual(1f, mat.GetFloat("_AlphaClip"), "cut-out");
        }

        [Test]
        public void PolyHavenPlanTakesTheGltfWithItsFilesWhenAsked()
        {
            const string json = "{\"fbx\":{\"1k\":{\"fbx\":{\"url\":\"https://dl.example/m/b_1k.fbx\"}}}," +
                "\"gltf\":{\"1k\":{\"gltf\":{\"url\":\"https://dl.example/g/b_1k.gltf\",\"include\":{\"b.bin\":{\"url\":\"https://dl.example/g/b.bin\"},\"textures/b_diff_1k.jpg\":{\"url\":\"https://dl.example/g/b_diff_1k.jpg\"},\"../evil.txt\":{\"url\":\"https://dl.example/x\"}}}}}}";
            MiniJson.TryParse(json, out var files);
            CollectionAssert.AreEquivalent(new[] { "model/b_1k.gltf", "model/b.bin", "model/textures/b_diff_1k.jpg" }, PolyHavenSource.Plan(files, AssetKind.Model, "1k", true).Select(p => p.Path));
            Assert.AreEqual("model/b_1k.fbx", PolyHavenSource.Plan(files, AssetKind.Model, "1k").First().Path, "FBX stays the default");
        }

        // ------------------------------------------------------------------------------------------ automatic scale

        [TestCase("Lantern", 25.66f, 0.01f)]
        [TestCase("Arm Chair 01", 90f, 0.01f)]
        [TestCase("Arm Chair 01", 9f, 0.1f)]
        [TestCase("Door", 200f, 0.01f)]
        [TestCase("Family Car", 450f, 0.01f)]
        [TestCase("Old Tree", 1500f, 0.01f)]
        [TestCase("Cottage House", 0.12f, 100f)]
        [TestCase("Wooden Stool", 0.45f, 1f)]
        [TestCase("Lantern", 0.3f, 1f)]
        [TestCase("Door", 2.1f, 1f)]
        [TestCase("Family Car", 4.5f, 1f)]
        public void TheNameDecidesWhatSizeIsPlausible(string name, float measured, float factor)
        {
            // The category guess is wrong on purpose: for a named thing the name wins over it.
            var r = SetupRules.FitScale(measured, 0f, AssetCategory.Environment, new[] { name });
            Assert.AreEqual(factor, r.Factor, 1e-4f, r.Note);
            Assert.IsTrue(r.Plausible, r.Note);
            if (factor != 1f) StringAssert.Contains("not plausible", r.Note);
        }

        [Test]
        public void ASlightlyOffSizeIsLeftAlone()
        {
            Assert.AreEqual(1f, SetupRules.FitScale(1.9f, 0f, AssetCategory.Prop, new[] { "chair" }).Factor, "a big chair is still a chair");
        }

        [Test]
        public void AUnitHintThatFitsWinsAndOneThatDoesNotIsIgnored()
        {
            var inches = new SetupRules.UnitHint { Factor = 0.0254f, Text = "The glTF's unit is inches" };
            Assert.AreEqual(0.01f, SetupRules.FitScale(100f, 0f, AssetCategory.Prop, new[] { "table" }).Factor, "no hint: centimeters is the nearest fit");
            var withHint = SetupRules.FitScale(100f, 0f, AssetCategory.Prop, new[] { "table" }, inches);
            Assert.AreEqual(0.0254f, withHint.Factor, 1e-5f);
            StringAssert.Contains("inches", withHint.Note);
            Assert.AreEqual(0.01f, SetupRules.FitScale(90f, 0f, AssetCategory.Prop, new[] { "chair" }, inches).Factor, "2.3 m is no chair: the hint is dropped");
        }

        [Test]
        public void AStatedSizeStillBeatsEverything()
        {
            Assert.AreEqual(0.01f, SetupRules.FitScale(100f, 1f, AssetCategory.Prop, new[] { "car" }).Factor, 1e-5f);
        }

        [Test]
        public void UnitWordsAndGltfExtrasAreRead()
        {
            Assert.AreEqual(0.01f, UnitHints.FromWord("Centimetres"));
            Assert.AreEqual(0.0254f, UnitHints.FromWord("in"));
            Assert.AreEqual(0f, UnitHints.FromWord("parsec"));
            string dir = Abs(Root);
            string path = Path.Combine(dir, "u.gltf");
            File.WriteAllText(path, "{\"asset\":{\"version\":\"2.0\",\"extras\":{\"unit\":\"cm\"}}}");
            var h = UnitHints.ForGltf(path);
            Assert.IsTrue(h.Has);
            Assert.AreEqual(0.01f, h.Factor);
            StringAssert.Contains("centimeters", h.Text);
            File.WriteAllText(path, "{\"asset\":{\"version\":\"2.0\"}}");
            Assert.IsFalse(UnitHints.ForGltf(path).Has);
        }

        [Test]
        public void ALanternInCentimetresComesInAtLanternSizeWithTheReasonOnItsInfo()
        {
            var res = Run("Lantern", MakeGlb(new Vector3(15.5f, 25.7f, 4.6f)), Vector3.zero);
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(0.01f, res.ScaleFactor, 1e-5f);
            Assert.AreEqual(0.257f, res.SizeMeters.y, 0.01f);
            var info = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath).GetComponent<AgesAssetInfo>();
            Assert.AreEqual(0.01f, info.importScale, 1e-5f);
            StringAssert.Contains("lantern", info.scaleNote);
            Assert.AreEqual(25.7f, info.fileSizeMeters.y, 0.1f);
        }

        [Test]
        public void AChairInMetresIsLeftAloneAndTheOverrideAndAutomaticButtonsWork()
        {
            var res = Run("Chair", MakeGlb(new Vector3(0.5f, 0.9f, 0.5f)), Vector3.zero);
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(1f, res.ScaleFactor);
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath);
            var info = prefab.GetComponent<AgesAssetInfo>();

            var big = AssetAutoSetup.Rescale(res.MainAssetPath, info, 9f);
            Assert.IsTrue(big.Ok, big.Error);
            info = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath).GetComponent<AgesAssetInfo>();
            Assert.AreEqual(9f, info.sizeMeters.y, 0.1f);
            Assert.AreEqual(AssetCategory.Prop, info.category, "the category is kept");
            StringAssert.Contains("You set", info.scaleNote);

            var auto = AssetAutoSetup.Rescale(res.MainAssetPath, info, 0f);
            Assert.IsTrue(auto.Ok, auto.Error);
            info = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath).GetComponent<AgesAssetInfo>();
            Assert.AreEqual(0.9f, info.sizeMeters.y, 0.02f, "automatic goes back to the file's size");
        }
    }
}
