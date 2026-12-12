// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit.Tests
{
    public sealed class RendererFeatureTests
    {
        const string Folder = "Assets/AGES/AgesKitTests";
        FakeRendererData _data;
        GameObject _user;

        [SetUp]
        public void SetUp()
        {
            AgesRendererFeatures.Register(typeof(ReflectionProbe), typeof(FakeRendererFeature));
            AgesPaths.Ensure(Folder);
            _data = ScriptableObject.CreateInstance<FakeRendererData>();
            AssetDatabase.CreateAsset(_data, AssetDatabase.GenerateUniqueAssetPath(Folder + "/FakeRenderer.asset"));
        }

        [TearDown]
        public void TearDown()
        {
            AgesRendererFeatures.Unregister(typeof(ReflectionProbe), typeof(FakeRendererFeature));
            if (_user != null) Object.DestroyImmediate(_user);
            if (AssetDatabase.IsValidFolder(Folder)) AssetDatabase.DeleteAsset(Folder);
        }

        [Test]
        public void EmptyFeatureEntriesAreFoundAndRemovedByTheFix()
        {
            var so = new SerializedObject(_data);
            so.FindProperty("m_RendererFeatures").arraySize = 2;
            so.FindProperty("m_RendererFeatureMap").arraySize = 2;
            so.ApplyModifiedProperties();
            Assert.AreEqual(2, AgesFixes.CountMissingRendererFeatures(_data));
            var issue = AgesFixes.MissingRendererFeaturesIssue(_data);
            Assert.IsNotNull(issue);
            Assert.IsNotNull(issue.Fix, "the issue offers a Fix button");
            issue.Fix();
            Assert.AreEqual(0, _data.FeatureCount);
            Assert.AreEqual(0, AgesFixes.CountMissingRendererFeatures(_data));
            Assert.IsNull(AgesFixes.MissingRendererFeaturesIssue(_data));
        }

        [Test]
        public void NothingIsAddedWhileNoSceneObjectNeedsTheFeature()
        {
            Assert.IsEmpty(AgesRendererFeatures.EnsureForOpenScenes(_data));
            Assert.AreEqual(0, _data.FeatureCount);
        }

        [Test]
        public void TheFeatureIsAddedOnceWhenAComponentThatNeedsItIsInTheScene()
        {
            _user = new GameObject("Needs a feature", typeof(ReflectionProbe));
            Assert.AreEqual(1, AgesRendererFeatures.MissingForOpenScenes(_data).Count);
            var added = AgesRendererFeatures.EnsureForOpenScenes(_data);
            Assert.AreEqual(1, added.Count);
            Assert.AreEqual(1, _data.FeatureCount);
            Assert.IsTrue(AgesFixes.HasRendererFeature(_data, typeof(FakeRendererFeature)));
            Assert.IsEmpty(AgesRendererFeatures.MissingForOpenScenes(_data));
            Assert.IsEmpty(AgesRendererFeatures.EnsureForOpenScenes(_data), "a second call adds nothing");
            Assert.AreEqual(1, _data.FeatureCount);
        }

        [Test]
        public void AnInactiveObjectCountsToo()
        {
            _user = new GameObject("Inactive", typeof(ReflectionProbe));
            _user.SetActive(false);
            Assert.AreEqual(1, AgesRendererFeatures.EnsureForOpenScenes(_data).Count);
        }

        [Test]
        public void TheBuiltInTableNamesRealTypesOrIsSkipped()
        {
            foreach (var (component, feature) in AgesRendererFeatures.Pairs())
            {
                Assert.IsTrue(typeof(Component).IsAssignableFrom(component), component.Name);
                Assert.IsTrue(typeof(ScriptableObject).IsAssignableFrom(feature), feature.Name);
            }
        }

        [Test]
        public void SetupStepListIsBuiltWithoutError()
        {
            Assert.DoesNotThrow(() => AgesProjectSetup.Pending());
        }
    }
}
