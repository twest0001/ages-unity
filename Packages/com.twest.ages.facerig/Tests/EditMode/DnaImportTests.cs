// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Facerig.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Facerig.Tests
{
    /// <summary>The .dna importer, its head, evaluation, expressions and head blending.</summary>
    public sealed class DnaImportTests
    {
        const string Data = "Packages/com.twest.ages.facerig/Tests/EditMode/Data/";
        readonly List<Object> _made = new List<Object>();

        [TearDown]
        public void TearDown()
        {
            foreach (var o in _made)
                if (o != null) Object.DestroyImmediate(o);
            _made.Clear();
        }

        T Keep<T>(T o) where T : Object { _made.Add(o); return o; }

        static byte[] Read(string file) => File.ReadAllBytes(Data + file);

        FaceRigAsset Cook(byte[] dna, DnaCookOptions options = default)
        {
            var rig = Keep(ScriptableObject.CreateInstance<FaceRigAsset>());
            rig.SetBlob(FaceRigDna.Cook(dna, options));
            return rig;
        }

        static string SamplesDir()
        {
            string dir = Environment.GetEnvironmentVariable("AGES_DNA_SAMPLES");
            if (string.IsNullOrEmpty(dir))
                dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "ages-test-data", "dna");
            return dir;
        }

        [TestCase("sample_v21.dna", 0x20001u)]
        [TestCase("sample_v28.dna", 0x20008u)]
        public void CooksSampleRig(string file, uint version)
        {
            var rig = Cook(Read(file));
            Assert.AreEqual(version, rig.sourceVersion);
            Assert.AreEqual(2, rig.lodCount);
            CollectionAssert.AreEqual(new[] { "root", "FACIAL_C_FacialRoot", "FACIAL_C_Jaw" }, rig.jointNames);
            CollectionAssert.AreEqual(new[] { "jaw_open", "brow_down_L" }, rig.blendShapeNames);
            CollectionAssert.AreEqual(new[] { "head_wm1_jawOpen" }, rig.animMapNames);
            CollectionAssert.AreEqual(new[] { "head_lod0_mesh" }, rig.meshNames);
            Assert.AreEqual("CTRL_expressions.jawOpen", rig.rawNames[2]);
            if (version >= 0x20005u) // the network layer of the written file is not evaluated
                Assert.AreNotEqual(0u, rig.flags & AgesFacerigH.AGES_FACERIG_RIG_UNSUPPORTED_NETWORKS);
        }

        [Test]
        public void CooksRigLogicBehaviourFile()
        {
            var rig = Cook(Read("rl_unit_behavior_test.dna"));
            Assert.Greater(rig.rawNames.Length, 0);
            Assert.Greater(rig.jointNames.Length, 0);
            Assert.AreEqual(0x20001u, rig.sourceVersion);
        }

        [Test]
        public void RejectsDamagedFile()
        {
            var bytes = Read("sample_v28.dna");
            Array.Resize(ref bytes, bytes.Length / 2);
            Assert.Throws<AgesException>(() => FaceRigDna.Cook(bytes));
            Assert.Throws<ArgumentException>(() => FaceRigDna.Cook(Array.Empty<byte>()));
        }

        [Test]
        public void SkipOptionsAndLods()
        {
            var bytes = Read("sample_v28.dna");
            var rig = Cook(bytes, new DnaCookOptions { firstLod = 1 });
            Assert.AreEqual(1, rig.lodCount);
            Assert.Throws<AgesException>(() => FaceRigDna.Cook(bytes, new DnaCookOptions { firstLod = 2 }));
            var limited = Cook(bytes, new DnaCookOptions { lodLimit = 1, skipBlendShapes = true, skipAnimatedMaps = true });
            Assert.AreEqual(1, limited.lodCount);
        }

        [TestCase("sample_v21.dna")]
        [TestCase("sample_v28.dna")]
        public void ReadsMesh(string file)
        {
            var bytes = Read(file);
            Assert.IsTrue(FaceRigDna.HasGeometry, "the installed library is older than the C# side");
            Assert.AreEqual(1, FaceRigDna.MeshCount(bytes));
            var mesh = FaceRigDna.ReadMesh(bytes, 0);
            Assert.AreEqual("head_lod0_mesh", mesh.name);
            Assert.AreEqual(5, mesh.positions.Length);   // four corners plus a UV seam copy
            Assert.AreEqual(3 * 3, mesh.triangles.Length); // a quad fan and a triangle
            Assert.IsTrue(mesh.skinned);
            Assert.AreEqual(1, mesh.targetChannels.Length);
            Assert.AreEqual(0, mesh.targetChannels[0]);
            // Units: the quad is 1 cm wide.
            float width = mesh.positions.Max(p => p.x) - mesh.positions.Min(p => p.x);
            Assert.AreEqual(0.01f, width, 1e-5f);
            for (int v = 0; v < mesh.positions.Length; v++)
                Assert.AreEqual(1f, mesh.boneWeights[v * 4] + mesh.boneWeights[v * 4 + 1] + mesh.boneWeights[v * 4 + 2] + mesh.boneWeights[v * 4 + 3], 1e-5f);
            // Every triangle faces along its vertex normals (front faces in Unity).
            for (int t = 0; t < mesh.triangles.Length; t += 3)
            {
                Vector3 a = mesh.positions[mesh.triangles[t]], b = mesh.positions[mesh.triangles[t + 1]], c = mesh.positions[mesh.triangles[t + 2]];
                Assert.Greater(Vector3.Dot(Vector3.Cross(b - a, c - a), mesh.normals[mesh.triangles[t]]), 0f);
            }
        }

        GameObject BuildHead(string file, out FaceRigAsset rig)
        {
            var bytes = Read(file);
            rig = Cook(bytes);
            var built = DnaHeadBuilder.Build("Head", bytes, rig, default, DnaMeshImport.FirstLod);
            foreach (var m in built.meshes) Keep(m);
            Assert.IsEmpty(built.notes);
            return Keep(built.root);
        }

        [Test]
        public void BuildsBoundHead()
        {
            var head = BuildHead("sample_v28.dna", out var rig);
            var face = head.GetComponent<AgesFaceRig>();
            Assert.AreSame(rig, face.rig);
            Assert.AreEqual(1, face.renderers.Length);
            var smr = face.renderers[0];
            Assert.AreEqual(3, smr.bones.Length);
            Assert.AreEqual(3, smr.sharedMesh.bindposes.Length);
            Assert.AreEqual(0, smr.sharedMesh.GetBlendShapeIndex("head_lod0_mesh__jaw_open"));
            Assert.IsTrue(face.joints.All(j => j.target != null), "every joint is bound");
            Assert.AreEqual(1, face.shapes.Length, "the one target binds to channel jaw_open");
            Assert.AreEqual(0, face.shapes[0].channel);
            Assert.AreEqual("FACIAL_C_Jaw", smr.bones[2].name);
            Assert.AreEqual("FACIAL_C_FacialRoot", smr.bones[2].parent.name);
        }

        [Test]
        public void EvaluatesHeadFromExpressions()
        {
            var head = BuildHead("sample_v28.dna", out _);
            var face = head.GetComponent<AgesFaceRig>();
            var expressions = head.AddComponent<AgesFaceExpressions>();
            Assert.AreEqual(3, expressions.MappedControlCount); // browDownL, browDownR, jawOpen
            var jaw = face.joints[2].target;
            Vector3 rest = jaw.localPosition;
            try
            {
                expressions.Set("browDownLeft", 1f);
                expressions.Apply();
                Assert.AreEqual(1f, face.controls[0]);
                Assert.IsTrue(FaceRigSystem.EvaluateImmediate(face));
                // Raw 0 drives the jaw 1 cm along the file's up axis and blend shape jaw_open fully.
                Assert.AreEqual(0.01f, jaw.localPosition.y - rest.y, 1e-4f);
                Assert.AreEqual(100f, face.renderers[0].GetBlendShapeWeight(0), 1e-3f);
                face.RestoreBindPose();
                Assert.AreEqual(rest, jaw.localPosition);
            }
            finally { face.Release(); }
        }

        [Test]
        public void ExpressionSetIsComplete()
        {
            Assert.AreEqual(52, FaceExpressionSet.Count);
            Assert.AreEqual(FaceExpressionSet.Count, FaceExpressionSet.Names.Distinct().Count());
            // Every expression maps onto at least one control of a full face rig's control list.
            var all = FaceExpressionSet.Resolve(new string[0], null);
            Assert.IsEmpty(all);
            var missing = new List<string>();
            FaceExpressionSet.Resolve(new string[0], missing);
            var full = missing.Distinct().ToArray();
            var terms = FaceExpressionSet.Resolve(full);
            CollectionAssert.AreEquivalent(Enumerable.Range(0, 52), terms.Select(t => t.expression).Distinct());
            foreach (var preset in FaceExpressionSet.Presets)
                foreach (var (expression, _) in preset.weights)
                    Assert.GreaterOrEqual(FaceExpressionSet.IndexOf(expression), 0, $"{preset.name}: {expression}");
        }

        [Test]
        public void BlendsRigsAndMeshes()
        {
            var a = BuildHead("sample_v28.dna", out var rigA);
            var rigB = Cook(Read("sample_v28.dna"));
            var blob = FaceRigDna.Blend(new[] { rigA, rigB }, new[] { 0.25f, 0.75f });
            Assert.Greater(blob.Length, 0);

            var meshA = a.GetComponent<AgesFaceRig>().renderers[0].sharedMesh;
            var meshB = Keep(Object.Instantiate(meshA));
            meshB.vertices = meshA.vertices.Select(v => v + new Vector3(0, 0, 0.04f)).ToArray();
            var blended = Keep(AgesFaceHeadBlend.BlendMeshes(new[] { meshA, meshB }, new[] { 0.5f, 0.5f }));
            Assert.AreEqual(meshA.vertexCount, blended.vertexCount);
            Assert.AreEqual(meshA.blendShapeCount, blended.blendShapeCount);
            for (int i = 0; i < meshA.vertexCount; i++)
                Assert.AreEqual(meshA.vertices[i].z + 0.02f, blended.vertices[i].z, 1e-6f);

            var blend = a.AddComponent<AgesFaceHeadBlend>();
            blend.heads = new[]
            {
                new AgesFaceHeadBlend.Head { rig = rigA, meshes = new[] { meshA }, weight = 1f },
                new AgesFaceHeadBlend.Head { rig = rigB, meshes = new[] { meshB }, weight = 1f },
            };
            blend.Blend();
            var face = a.GetComponent<AgesFaceRig>();
            Assert.AreSame(blend.BlendedRig, face.rig);
            Assert.AreNotSame(meshA, face.renderers[0].sharedMesh);
            Assert.AreEqual(1, face.shapes.Length, "the blended mesh is bound again");
            Object.DestroyImmediate(blend);
        }

        [Test]
        public void BlendRejectsOtherLayouts()
        {
            var a = Cook(Read("sample_v28.dna"));
            var b = Cook(Read("rl_unit_behavior_test.dna"));
            Assert.Throws<AgesException>(() => FaceRigDna.Blend(new[] { a, b }, new[] { 0.5f, 0.5f }));
            Assert.Throws<ArgumentException>(() => FaceRigDna.Blend(new[] { a }, new[] { 0.5f, 0.5f }));
        }

        [Test]
        public void ImporterMakesRigAndHead()
        {
            const string folder = "Assets/AgesDnaImportTest";
            if (!AssetDatabase.IsValidFolder(folder)) AssetDatabase.CreateFolder("Assets", "AgesDnaImportTest");
            string path = folder + "/sample_v28.dna";
            try
            {
                File.Copy(Data + "sample_v28.dna", path, true);
                AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
                Assert.IsInstanceOf<DnaImporter>(AssetImporter.GetAtPath(path));
                var rig = AssetDatabase.LoadMainAssetAtPath(path) as FaceRigAsset;
                Assert.IsNotNull(rig, "the rig is the main object");
                Assert.IsTrue(rig.IsCooked);
                Assert.AreEqual("", rig.importError);
                var all = AssetDatabase.LoadAllAssetsAtPath(path);
                var head = all.OfType<GameObject>().FirstOrDefault(g => g.GetComponent<AgesFaceRig>() != null);
                Assert.IsNotNull(head, "the head is a sub-asset");
                Assert.AreEqual(1, all.OfType<Mesh>().Count());
                Assert.AreEqual(rig, head.GetComponent<AgesFaceRig>().rig);

                var settings = new SerializedObject(AssetImporter.GetAtPath(path));
                settings.FindProperty(nameof(DnaImporter.meshes)).enumValueIndex = (int)DnaMeshImport.None;
                settings.ApplyModifiedPropertiesWithoutUndo();
                AssetDatabase.WriteImportSettingsIfDirty(path);
                AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
                Assert.AreEqual(DnaMeshImport.None, ((DnaImporter)AssetImporter.GetAtPath(path)).meshes);
                all = AssetDatabase.LoadAllAssetsAtPath(path);
                Assert.IsFalse(all.OfType<GameObject>().Any(), "no head without meshes");
                Assert.IsEmpty(all.OfType<Mesh>());
                Assert.IsEmpty(DnaImporterEditor.Diagnose(AssetDatabase.LoadMainAssetAtPath(path) as FaceRigAsset)
                    .Where(i => i.Severity == Ages.EditorKit.AgesSeverity.Error));
            }
            finally { AssetDatabase.DeleteAsset(folder); }
        }

        // ---- full face files kept outside git ------------------------------------------

        static IEnumerable<string> Samples(string name)
        {
            string dir = SamplesDir();
            foreach (var sub in new[] { dir, Path.Combine(dir, "local-only") })
            {
                string path = Path.Combine(sub, name);
                if (File.Exists(path)) yield return path;
            }
        }

        [Test]
        public void FullFaceSample()
        {
            string path = Samples("SKM_Face.dna").FirstOrDefault();
            if (path == null) Assert.Ignore($"no SKM_Face.dna under {SamplesDir()}");
            var bytes = File.ReadAllBytes(path);
            var rig = Cook(bytes);
            Assert.Greater(rig.guiNames.Length, 100);
            Assert.Greater(rig.jointNames.Length, 500);
            var terms = FaceExpressionSet.Resolve(rig.rawNames, null);
            Assert.AreEqual(52, terms.Select(t => t.expression).Distinct().Count(), "every expression drives a control");
            var mesh = FaceRigDna.ReadMesh(bytes, 0, false);
            Assert.Greater(mesh.positions.Length, 10000);
            // A head about 30 cm tall, standing up in Unity space.
            var bounds = new Bounds(mesh.positions[0], Vector3.zero);
            foreach (var p in mesh.positions) bounds.Encapsulate(p);
            Assert.That(bounds.size.y, Is.InRange(0.2f, 0.5f));
        }

        [Test]
        public void FullHeadBuilds()
        {
            string path = Samples("Ada_21.dna").FirstOrDefault() ?? Samples("SKM_Face.dna").FirstOrDefault();
            if (path == null) Assert.Ignore($"no Ada_21.dna or SKM_Face.dna under {SamplesDir()}");
            var bytes = File.ReadAllBytes(path);
            var rig = Cook(bytes);
            var clock = System.Diagnostics.Stopwatch.StartNew();
            var built = DnaHeadBuilder.Build("Head", bytes, rig, default, DnaMeshImport.FirstLod);
            clock.Stop();
            foreach (var m in built.meshes) Keep(m);
            Keep(built.root);
            var face = built.root.GetComponent<AgesFaceRig>();
            int shapes = built.meshes.Sum(m => m.blendShapeCount);
            Debug.Log($"AGES-INFO facerig.full_head {Path.GetFileName(path)}: {built.meshes.Count} meshes, " +
                $"{built.meshes.Sum(m => m.vertexCount)} vertices, {shapes} blend shapes, {face.shapes.Length} bound, " +
                $"{face.joints.Count(j => j.target != null)}/{face.joints.Length} joints, {clock.ElapsedMilliseconds} ms");
            Assert.IsEmpty(built.notes);
            Assert.Greater(built.meshes.Count, 3);
            Assert.IsTrue(face.joints.All(j => j.target != null));
            Assert.AreEqual(shapes, face.shapes.Length, "every blend shape binds to its channel");
            face.controls[Array.IndexOf(rig.rawNames, "CTRL_expressions.jawOpen")] = 1f;
            try { Assert.IsTrue(FaceRigSystem.EvaluateImmediate(face)); }
            finally { face.RestoreBindPose(); face.Release(); }
        }

        [Test]
        public void FullHeadsBlend()
        {
            string a = Samples("Ada_21.dna").FirstOrDefault(), b = Samples("Taro_21.dna").FirstOrDefault();
            if (a == null || b == null) Assert.Ignore($"no Ada_21.dna and Taro_21.dna under {SamplesDir()}/local-only");
            var rigA = Cook(File.ReadAllBytes(a));
            var rigB = Cook(File.ReadAllBytes(b));
            var blob = FaceRigDna.Blend(new[] { rigA, rigB }, new[] { 0.5f, 0.5f });
            var blended = Keep(ScriptableObject.CreateInstance<FaceRigAsset>());
            blended.SetBlob(blob);
            Assert.AreEqual(rigA.jointNames.Length, blended.jointNames.Length);
            var neutralA = AgesFacerigLibrary.Neutral(rigA.Register(), (uint)rigA.jointNames.Length);
            var neutralB = AgesFacerigLibrary.Neutral(rigB.Register(), (uint)rigB.jointNames.Length);
            var neutral = AgesFacerigLibrary.Neutral(blended.Register(), (uint)blended.jointNames.Length);
            for (int j = 0; j < neutral.Length; j += 37)
                Assert.AreEqual(0.5f * (neutralA[j].pos.y + neutralB[j].pos.y), neutral[j].pos.y, 1e-4f);
        }
    }
}
