// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using Ages.Gi.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Gi.Tests
{
    /// <summary>Issue fixes and automatic membership of the GI World.</summary>
    public sealed class GiFixTests
    {
        AgesGIWorld _world;

        [SetUp]
        public void SetUp()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            _world = new GameObject("GI World").AddComponent<AgesGIWorld>();
            _world.AutomaticObjects = false; // like a world made before automatic objects existed
        }

        [TearDown]
        public void TearDown()
        {
            Object.DestroyImmediate(_world.gameObject);
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            if (AssetDatabase.IsValidFolder("Assets/AGES/GI")) AssetDatabase.DeleteAsset("Assets/AGES/GI");
        }

        static GameObject Cube(string name = "Cube")
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            return go;
        }

        static AgesIssue Find(AgesGIWorld world, string messagePart) =>
            AgesGiChecks.Scene(world).FirstOrDefault(i => i.Message.Contains(messagePart));

        [Test]
        public void NoGiObjects_Fix_TurnsOnAutomaticAndTheIssueIsGone()
        {
            Cube(); Cube();
            Assert.IsFalse(_world.AutomaticObjects);
            var issue = Find(_world, "No mesh takes part");
            Assert.IsNotNull(issue, "the issue is shown");
            Assert.AreEqual("Turn on automatic objects", issue.FixLabel);
            Assert.IsTrue(IssueList.RunFix(issue));
            _world.UpdateAutomatic(true);
            Assert.IsTrue(_world.AutomaticObjects);
            Assert.AreEqual(2, AgesGIObject.Enabled.Count);
            Assert.IsNull(Find(_world, "No mesh takes part"));
            Assert.IsNull(Find(_world, "no mesh qualifies"));
        }

        [Test]
        public void QualityNone_CreateDefault_AssignsAnAssetUnderAssetsAgesGi()
        {
            var issue = Find(_world, "No quality asset");
            Assert.IsNotNull(issue);
            Assert.AreEqual("Create quality asset", issue.FixLabel);
            Assert.IsNull(_world.Quality);
            Assert.IsTrue(IssueList.RunFix(issue));
            Assert.IsNotNull(_world.Quality);
            string path = AssetDatabase.GetAssetPath(_world.Quality);
            StringAssert.StartsWith("Assets/AGES/GI/", path);
            Assert.IsNull(Find(_world, "No quality asset"));
        }

        [Test]
        public void DistanceFieldIssueNamesNoCodeIdentifier()
        {
            var issue = Find(_world, "distance fields");
            if (issue == null) Assert.Pass("the optional bridge is installed and set up");
            StringAssert.DoesNotContain("DistanceFieldsRequested", issue.Message);
            StringAssert.DoesNotContain("AgesGIWorld", issue.Message);
        }

        [Test]
        public void Automatic_AddedObjectsJoinAndRemovedOnesLeave()
        {
            _world.AutomaticObjects = true;
            _world.UpdateAutomatic(true);
            Assert.AreEqual(0, AgesGIObject.Enabled.Count);

            var a = Cube("A");
            _world.NotifyChanged(a); // what the editor change events do
            _world.UpdateAutomatic();
            Assert.AreEqual(1, AgesGIObject.Enabled.Count, "added object joins");
            Assert.AreEqual(1, _world.AutomaticCount);
            Assert.AreNotEqual(0, (int)(a.GetComponent<AgesGIObject>().hideFlags & HideFlags.DontSave), "members are hidden and not saved");

            Object.DestroyImmediate(a);
            _world.UpdateAutomatic(true);
            Assert.AreEqual(0, AgesGIObject.Enabled.Count, "destroyed object leaves");
            Assert.AreEqual(0, _world.AutomaticCount);
        }

        [Test]
        public void Automatic_InstantiatedObjectsAreFoundByTheScan()
        {
            _world.AutomaticObjects = true;
            var original = Cube("Original");
            _world.UpdateAutomatic(true);
            Assert.AreEqual(1, _world.AutomaticCount);
            var copy = Object.Instantiate(original);
            Assert.AreEqual(1, _world.AutomaticCount);
            _world.UpdateAutomatic(true);
            Assert.AreEqual(2, _world.AutomaticCount, "a runtime instance is picked up without any step");
            Assert.AreEqual(1, copy.GetComponents<AgesGIObject>().Length);
        }

        [Test]
        public void Automatic_OptOutLayerAndDisabledRenderersStayOut()
        {
            _world.AutomaticObjects = true;
            var optOut = Cube("OptOut");
            optOut.AddComponent<AgesGIOptOut>();
            var parent = new GameObject("Parent");
            parent.AddComponent<AgesGIOptOut>();
            var child = Cube("Child");
            child.transform.SetParent(parent.transform);
            var layered = Cube("Layered");
            layered.layer = 5;
            var disabled = Cube("Disabled");
            disabled.GetComponent<MeshRenderer>().enabled = false;
            var normal = Cube("Normal");
            _world.AutomaticLayers = ~(1 << 5);
            _world.UpdateAutomatic(true);
            Assert.AreEqual(1, _world.AutomaticCount);
            Assert.IsNotNull(normal.GetComponent<AgesGIObject>());
            Assert.IsNull(optOut.GetComponent<AgesGIObject>());
            Assert.IsNull(child.GetComponent<AgesGIObject>(), "an opt-out parent covers its children");
            Assert.IsNull(layered.GetComponent<AgesGIObject>());

            disabled.GetComponent<MeshRenderer>().enabled = true;
            _world.NotifyChanged(disabled);
            _world.UpdateAutomatic();
            Assert.AreEqual(2, _world.AutomaticCount, "enabling a renderer adds it");
            normal.AddComponent<AgesGIOptOut>();
            _world.UpdateAutomatic(true);
            Assert.AreEqual(1, _world.AutomaticCount, "a new opt-out removes a member");
        }

        [Test]
        public void Automatic_ExplicitGiObjectsAreLeftAlone_AndTurningOffRemovesOnlyAutomaticOnes()
        {
            var manual = Cube("Manual");
            var kept = manual.AddComponent<AgesGIObject>();
            var auto = Cube("Auto");
            _world.AutomaticObjects = true;
            _world.UpdateAutomatic(true);
            Assert.AreEqual(1, _world.AutomaticCount);
            Assert.AreEqual(2, AgesGIObject.Enabled.Count);
            _world.AutomaticObjects = false;
            Assert.AreEqual(0, _world.AutomaticCount);
            Assert.AreEqual(1, AgesGIObject.Enabled.Count);
            Assert.IsTrue(kept != null && AgesGIObject.Enabled.Contains(kept));
            Assert.IsNull(auto.GetComponent<AgesGIObject>());
        }

        [Test]
        public void Automatic_ScanOfAThousandRenderersIsIncremental()
        {
            _world.AutomaticObjects = true;
            for (int i = 0; i < 1000; i++) Cube("C" + i).transform.position = new Vector3(i, 0, 0);
            _world.UpdateAutomatic(true);
            Assert.AreEqual(1000, _world.AutomaticCount);
            var sw = System.Diagnostics.Stopwatch.StartNew();
            for (int i = 0; i < 20; i++) _world.UpdateAutomatic(true); // a scan with nothing new
            sw.Stop();
            Assert.Less(sw.ElapsedMilliseconds / 20.0, 50.0, "a scan with nothing new is cheap");
            Assert.AreEqual(1000, _world.AutomaticCount);
        }

        [Test]
        public void SceneWithoutAWorld_Fix_AddsOneWithAutomaticOn()
        {
            Object.DestroyImmediate(_world.gameObject);
            var issue = AgesGiChecks.Scene(null).First();
            Assert.AreEqual("Add GI World", issue.FixLabel);
            Assert.IsTrue(IssueList.RunFix(issue));
            _world = Object.FindAnyObjectByType<AgesGIWorld>();
            Assert.IsNotNull(_world);
            Assert.IsTrue(_world.AutomaticObjects);
        }
    }
}
