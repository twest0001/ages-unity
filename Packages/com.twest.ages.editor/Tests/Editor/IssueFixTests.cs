// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;
using UnityEngine.UIElements;

namespace Ages.EditorKit.Tests
{
    public sealed class IssueFixTests
    {
        const string TestFolder = "Assets/AGES/AgesKitTests";

        [TearDown]
        public void TearDown()
        {
            if (AssetDatabase.IsValidFolder(TestFolder)) AssetDatabase.DeleteAsset(TestFolder);
        }

        [Test]
        public void FixButtonShowsItsLabelAndRunsTheFix()
        {
            int ran = 0;
            var list = new IssueList();
            list.Set(new[] { AgesIssue.Warning("w").WithFix("Add all scene meshes", () => ran++) });
            var buttons = list.Query<Button>(className: "ages-issue__fix").ToList();
            Assert.AreEqual(1, buttons.Count);
            Assert.AreEqual("Add all scene meshes", buttons[0].text);
            Assert.IsTrue(IssueList.RunFix(list.Issues[0]));
            Assert.AreEqual(1, ran);
        }

        [Test]
        public void FixAllNeedsTwoFixableIssuesAndSkipsInfo()
        {
            var list = new IssueList();
            list.Set(new[] { AgesIssue.Warning("a").WithFix("A", () => { }) });
            Assert.AreEqual(0, list.Query<Button>(className: "ages-issues__fixall").ToList().Count);

            int a = 0, b = 0, info = 0;
            list.Set(new[]
            {
                AgesIssue.Error("a").WithFix("A", () => a++),
                AgesIssue.Warning("b").WithFix("B", () => b++),
                AgesIssue.Info("c").WithFix("C", () => info++),
            });
            var all = list.Query<Button>(className: "ages-issues__fixall").ToList();
            Assert.AreEqual(1, all.Count);
            StringAssert.Contains("2", all[0].text);
            Assert.AreEqual(2, list.FixAll());
            Assert.AreEqual((1, 1, 0), (a, b, info));
        }

        [Test]
        public void FixedEventLetsTheOwnerRevalidate()
        {
            bool broken = true;
            IEnumerable<AgesIssue> Validate()
            {
                if (broken) yield return AgesIssue.Warning("broken").WithFix("Repair", () => broken = false);
                if (broken) yield return AgesIssue.Error("also broken").WithFix("Repair too", () => broken = false);
            }
            var list = new IssueList();
            list.Fixed += () => list.Set(Validate());
            list.Set(Validate());
            Assert.AreEqual(2, list.Issues.Count);
            list.FixAll();
            Assert.AreEqual(0, list.Issues.Count);
        }

        [Test]
        public void AThrowingFixDoesNotStopTheOthers()
        {
            int ran = 0;
            var list = new IssueList();
            list.Set(new[]
            {
                AgesIssue.Error("x").WithFix("Boom", () => throw new System.InvalidOperationException("boom")),
                AgesIssue.Warning("y").WithFix("Fine", () => ran++),
            });
            LogAssert.Expect(LogType.Error, new System.Text.RegularExpressions.Regex("A fix failed: boom"));
            Assert.AreEqual(1, list.FixAll());
            Assert.AreEqual(1, ran);
        }

        [Test]
        public void FixesShareOneUndoStep()
        {
            var go = new GameObject("undo-target");
            try
            {
                var list = new IssueList();
                list.Set(new[]
                {
                    AgesIssue.Warning("a").WithFix("A", () => Undo.AddComponent<BoxCollider>(go)),
                    AgesIssue.Warning("b").WithFix("B", () => Undo.AddComponent<SphereCollider>(go)),
                });
                list.FixAll();
                Assert.IsNotNull(go.GetComponent<BoxCollider>());
                Assert.IsNotNull(go.GetComponent<SphereCollider>());
                Undo.PerformUndo();
                Assert.IsNull(go.GetComponent<BoxCollider>(), "one undo reverts both fixes");
                Assert.IsNull(go.GetComponent<SphereCollider>());
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void DefaultAssetsGoUnderAssetsAgesNeverTheRoot()
        {
            var asset = AgesFixes.CreateAsset<KitTestSettings>();
            string path = AssetDatabase.GetAssetPath(asset);
            StringAssert.StartsWith(TestFolder + "/", path);
            Assert.IsFalse(AgesPaths.IsAtAssetsRoot(path));
        }

        [Test]
        public void CreateDefaultAndAssignFillsANoneField()
        {
            var owner = ScriptableObject.CreateInstance<KitTestOwner>();
            try
            {
                var issue = AgesIssue.Info("none").WithCreateDefault(owner, "settings");
                Assert.IsNotNull(issue.Fix, "a field whose type has [AgesDefaultAsset] gets a fix");
                Assert.IsTrue(IssueList.RunFix(issue));
                Assert.IsNotNull(owner.settings);
                StringAssert.StartsWith(TestFolder + "/", AssetDatabase.GetAssetPath(owner.settings));
            }
            finally { Object.DestroyImmediate(owner); }
        }

        [Test]
        public void SceneDataFolderIsNextToTheSceneAndNeverTheRoot()
        {
            Assert.AreEqual("Assets/Scenes/Main/AGES/GI", AgesPaths.ForScenePath("Assets/Scenes/Main.unity", "GI"));
            Assert.AreEqual("Assets/Level1/AGES/GI", AgesPaths.ForScenePath("Assets/Level1.unity", "GI"));
            Assert.AreEqual(AgesPaths.Shared("GI"), AgesPaths.ForScenePath("", "GI"), "an unsaved scene uses the shared folder");
            StringAssert.StartsWith("Assets/", AgesPaths.Root);
            Assert.AreNotEqual("Assets", AgesPaths.Root);
        }
    }
}
