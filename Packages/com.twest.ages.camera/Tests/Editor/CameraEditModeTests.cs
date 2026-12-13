// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Cameras.Editor;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Cameras.Tests
{
    public sealed unsafe class CameraEditModeTests
    {
        static AgesCameraSet NewSet(params string[] mainRigs)
        {
            var set = ScriptableObject.CreateInstance<AgesCameraSet>();
            foreach (var name in mainRigs) set.rigs.Add(new RigData { name = name, layer = RigLayer.Main });
            set.defaultRig = mainRigs.Length > 0 ? mainRigs[0] : "";
            return set;
        }

        [Test]
        public void BindingStructSizesMatchTheNativeLibrary()
        {
            foreach (var (name, type, size) in AgesCameraH.Structs)
                Assert.AreEqual(size, Unity.Collections.LowLevel.Unsafe.UnsafeUtility.SizeOf(type), name);
        }

        [Test]
        public void LibraryOpensWithTheExpectedApiVersion()
        {
            var handle = CameraSystem.Handle;
            handle.Open();
            Assert.AreEqual(AgesCameraH.AGES_CAMERA_API_MAJOR, handle.Desc->api_major);
        }

        [Test]
        public void EveryCameraSetInTheProjectPassesTheChecks()
        {
            var guids = UnityEditor.AssetDatabase.FindAssets("t:" + nameof(AgesCameraSet));
            Assert.Greater(guids.Length, 0, "no camera sets found");
            foreach (var guid in guids)
            {
                var path = UnityEditor.AssetDatabase.GUIDToAssetPath(guid);
                var problems = CameraSetChecks.Check(UnityEditor.AssetDatabase.LoadAssetAtPath<AgesCameraSet>(path));
                CollectionAssert.IsEmpty(problems, path + ": " + string.Join(" ", problems));
            }
        }

        [Test]
        public void ValidSetPassesTheChecksAndCooks()
        {
            var set = NewSet("Follow", "Wide");
            try { CollectionAssert.IsEmpty(CameraSetChecks.Check(set)); }
            finally { Object.DestroyImmediate(set); }
        }

        [Test]
        public void DuplicateRigNamesAreReported()
        {
            var set = NewSet("Follow", "Follow");
            try { Assert.IsTrue(CameraSetChecks.Check(set).Any(p => p.Contains("Two rigs are called 'Follow'"))); }
            finally { Object.DestroyImmediate(set); }
        }

        [Test]
        public void DefaultRigThatIsNotAMainRigIsReported()
        {
            var set = NewSet("Follow");
            set.defaultRig = "Nowhere";
            try { Assert.IsTrue(CameraSetChecks.Check(set).Any(p => p.Contains("Default rig 'Nowhere'"))); }
            finally { Object.DestroyImmediate(set); }
        }

        [Test]
        public void TransitionToAnUnknownRigIsReported()
        {
            var set = NewSet("Follow");
            set.sharedTransitions.Add(new TransitionData { fromRig = "Follow", toRig = "Ghost" });
            try { Assert.IsTrue(CameraSetChecks.Check(set).Any(p => p.Contains("unknown rig 'Ghost'"))); }
            finally { Object.DestroyImmediate(set); }
        }
    }
}
