// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Anim.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Anim.Tests
{
    public sealed class ModelSetupTests
    {
        const string Folder = "Assets/AGES/AnimSetupTests";
        GameObject _model;

        [SetUp]
        public void SetUp()
        {
            Ages.EditorKit.AgesPaths.Ensure(Folder);
            var root = new GameObject("Hero");
            var hips = new GameObject("Hips");
            hips.transform.SetParent(root.transform);
            var spine = new GameObject("Spine");
            spine.transform.SetParent(hips.transform);
            spine.transform.localPosition = new Vector3(0, 1, 0);
            _model = PrefabUtility.SaveAsPrefabAsset(root, Folder + "/Hero.prefab");
            Object.DestroyImmediate(root);
        }

        [TearDown]
        public void TearDown()
        {
            if (AssetDatabase.IsValidFolder(Folder)) AssetDatabase.DeleteAsset(Folder);
        }

        static AnimationClip Wave()
        {
            var clip = new AnimationClip { name = "Wave" };
            clip.SetCurve("Hips", typeof(Transform), "localPosition.x", AnimationCurve.Linear(0, 0, 1, 1));
            return clip;
        }

        [Test]
        public void OneCallMakesTheSkeletonAndAClipPerAnimationClip()
        {
            var clip = Wave();
            AssetDatabase.CreateAsset(clip, Folder + "/Wave.anim");
            var result = AgesModelSetup.SetUp(_model, new[] { clip });
            Assert.IsNotNull(result.skeleton);
            Assert.IsTrue(result.skeleton.IsCooked, result.skeleton.CookError);
            Assert.AreEqual(1, result.createdSkeletons);
            Assert.AreEqual(1, result.clips.Count);
            Assert.AreEqual(1, result.createdClips);
            Assert.AreSame(result.skeleton, result.clips[0].skeleton);
            Assert.IsTrue(AssetDatabase.GetAssetPath(result.skeleton).StartsWith("Assets/AGES/AnimSetupTests") ||
                          AssetDatabase.GetAssetPath(result.skeleton).StartsWith("Assets/AGES/Animation"));
        }

        [Test]
        public void RunningItAgainReusesWhatExists()
        {
            var clip = Wave();
            AssetDatabase.CreateAsset(clip, Folder + "/Wave.anim");
            var first = AgesModelSetup.SetUp(_model, new[] { clip });
            var second = AgesModelSetup.SetUp(_model, new[] { clip });
            Assert.AreSame(first.skeleton, second.skeleton);
            Assert.AreEqual(0, second.createdSkeletons);
            Assert.AreEqual(0, second.createdClips);
            Assert.AreSame(first.clips[0], second.clips[0]);
        }

        [Test]
        public void ClipsOfAModelWithoutAnimationIsEmpty() =>
            Assert.AreEqual(0, AgesModelSetup.ClipsOf(_model).Count);
    }
}
