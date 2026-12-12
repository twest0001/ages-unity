// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Deform.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Deform.Tests
{
    public sealed class CookOnImportTests
    {
        const string Folder = "Assets/AGES/DeformCookTests";
        DeformGraphAsset _graph;

        [SetUp]
        public void SetUp()
        {
            Ages.EditorKit.AgesPaths.Ensure(Folder);
            _graph = DeformTemplates.LinearBlendSkin();
            AssetDatabase.CreateAsset(_graph, Folder + "/Skin.asset");
        }

        [TearDown]
        public void TearDown()
        {
            if (AssetDatabase.IsValidFolder(Folder)) AssetDatabase.DeleteAsset(Folder);
        }

        [Test]
        public void ANewGraphIsCookedOnceAndLeftAloneUntilItChanges()
        {
            Assert.IsTrue(DeformCooker.IsStale(_graph), "no program yet");
            Assert.IsTrue(DeformCookOnImport.CookIfNeeded(_graph));
            var program = AssetDatabase.LoadAssetAtPath<DeformerProgramAsset>(DeformCooker.ProgramPath(_graph));
            Assert.IsNotNull(program);
            Assert.AreEqual(DeformCooker.SourceHash(_graph), program.sourceHash);
            Assert.IsFalse(DeformCooker.IsStale(_graph));
            Assert.IsFalse(DeformCookOnImport.CookIfNeeded(_graph), "an up to date graph is not cooked again");

            _graph.variables.Add(new DeformGraphAsset.Variable { name = "extra", type = DeformGraphAsset.ValueType.Float });
            Assert.IsTrue(DeformCooker.IsStale(_graph), "an edit makes the cook stale");
        }

        [Test]
        public void CookOnImportCanBeTurnedOffPerGraph()
        {
            _graph.cookOnImport = false;
            Assert.IsFalse(DeformCookOnImport.CookIfNeeded(_graph));
            Assert.IsNull(AssetDatabase.LoadAssetAtPath<DeformerProgramAsset>(DeformCooker.ProgramPath(_graph)));
        }
    }
}
