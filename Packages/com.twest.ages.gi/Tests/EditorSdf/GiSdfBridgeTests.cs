// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using Ages.Gi.Editor;
using Ages.Gi.Sdf;
using Ages.Sdf;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Gi.Tests
{
    /// <summary>Only compiled when the distance field package is installed.</summary>
    public sealed class GiSdfBridgeTests
    {
        [SetUp]
        public void SetUp() => EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        [TearDown]
        public void TearDown() => EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        [Test]
        public void DistanceFieldIssue_Fix_SetsUpWorldAndBridge_AndTheIssueIsGone()
        {
            var world = new GameObject("GI World").AddComponent<AgesGIWorld>();
            var issue = AgesGiChecks.Scene(world).FirstOrDefault(i => i.FixLabel == "Set up distance fields");
            Assert.IsNotNull(issue, "the issue offers the setup when sdf is installed");
            Assert.IsTrue(IssueList.RunFix(issue));
            Assert.IsNotNull(Object.FindAnyObjectByType<SdfWorld>());
            Assert.IsNotNull(Object.FindAnyObjectByType<AgesGiSdfBridge>());
            Assert.IsTrue(Object.FindAnyObjectByType<SdfWorld>().AutomaticOccluders);
            Assert.IsNull(AgesGiChecks.Scene(world).FirstOrDefault(i => i.FixLabel == "Set up distance fields"));
        }
    }
}
