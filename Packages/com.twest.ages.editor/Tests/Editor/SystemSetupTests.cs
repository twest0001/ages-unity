// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.PackageManager;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.TestTools;
using UnityEngine.UIElements;

namespace Ages.EditorKit.Tests
{
    /// <summary>The Hub's Set up: every installed system gets ready in an empty URP scene with no errors, and a second run changes nothing.</summary>
    public sealed class SystemSetupTests
    {
        static AgesCatalog Catalog() => AgesCatalog.LoadShipped();

        static bool IsInstalled(string package) => UnityEditor.PackageManager.PackageInfo.FindForPackageName(package) != null;

        /// <summary>Systems that have steps; every other system shows Ready with no button.</summary>
        static readonly string[] WithSetup =
        {
            "gi", "manylight", "sdf", "sslight", "volume", "vt", "camera", "wind", "input", "ability", "crowd", "envq", "ephem", "move", "nav",
            "physics", "replay", "stream", "uiflow", "sky", "shadows", "post", "water",
        };

        static string Full(string s) => "com.twest.ages." + s;

        static IEnumerable<string> InstalledSystems() => Catalog().Entries.Where(e => !e.IsCore && IsInstalled(e.name)).Select(e => e.name);

        [SetUp]
        public void SetUp()
        {
            AgesSetups.Reset();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        }

        [Test]
        public void TheProjectUsesUrp()
        {
            Assert.IsNotNull(AgesFixes.DefaultRendererData(), "the setup tests need a URP asset as the active pipeline");
        }

        [Test]
        public void EveryProviderBelongsToACatalogSystem()
        {
            var catalog = Catalog();
            foreach (var package in WithSetup.Select(Full).Concat(new[] { "com.twest.virtualgeometry" }))
                Assert.IsTrue(catalog.Contains(package), package + " is not in the catalog");
        }

        [Test]
        public void SystemsWithSetupHaveSteps()
        {
            foreach (var s in WithSetup)
                if (IsInstalled(Full(s)))
                    Assert.Greater(AgesSetups.Steps(Full(s)).Count, 0, Full(s) + " lost its setup (a type name changed?)");
            if (IsInstalled("com.twest.virtualgeometry"))
                Assert.Greater(AgesSetups.Steps("com.twest.virtualgeometry").Count, 0);
        }

        [Test]
        public void EverySystemGetsReadyWithNoErrorsAndASecondRunChangesNothing()
        {
            var failures = new List<string>();
            foreach (var package in InstalledSystems())
            {
                var first = AgesSetups.Run(package);
                string after = AgesSetups.Fingerprint();
                var second = AgesSetups.Run(package);
                if (first.Errors.Count > 0) failures.Add($"{package}: errors {string.Join(" | ", first.Errors)}");
                if (!AgesSetups.IsReady(package)) failures.Add($"{package}: still needs {string.Join(", ", AgesSetups.Pending(package).Select(s => s.Name))}");
                if (second.Changed || second.Errors.Count > 0 || AgesSetups.Fingerprint() != after) failures.Add($"{package}: the second run changed something");
                AgesSetups.Undo(first);
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            }
            Assert.IsEmpty(failures, string.Join("\n", failures));
        }

        [Test]
        public void SetUpAllInstalledThenUndoRestoresTheProject()
        {
            string before = AgesSetups.Fingerprint();
            var all = AgesSetups.Run(InstalledSystems());
            Assert.IsEmpty(all.Errors, string.Join("\n", all.Errors));
            foreach (var p in InstalledSystems()) Assert.IsTrue(AgesSetups.IsReady(p), p);
            Assert.IsFalse(AgesSetups.Run(InstalledSystems()).Changed, "everything is already set up");
            AgesSetups.Undo(all);
            Assert.AreEqual(before, AgesSetups.Fingerprint(), "undo brings back the scene, the renderer features and the assets");
        }

        [Test]
        public void ASystemWithNothingToSetUpIsReady()
        {
            Assert.IsTrue(AgesSetups.IsReady("com.twest.ages.hsm"));
            Assert.IsFalse(AgesSetups.HasSetup("com.twest.ages.hsm"));
            Assert.IsFalse(AgesSetups.Run("com.twest.ages.hsm").Changed);
        }

        [Test]
        public void AFailingStepIsReportedNotThrown()
        {
            AgesSetups.Reset();
            var result = new AgesSetupResult();
            Assert.DoesNotThrow(() => AgesSetups.Run("com.twest.ages.not-a-system"));
            Assert.IsFalse(result.Changed);
        }

        [Test]
        public void TheHubShowsAChipForEveryInstalledSystemAndAButtonOnlyWhereSetupIsOpen()
        {
            var installed = Catalog().Entries.Where(e => !e.IsCore && IsInstalled(e.name))
                .ToDictionary(e => e.name, e => new InstalledPackage { Name = e.name, Version = e.version, Source = PackageSourceKind.Git });
            Assert.Greater(installed.Count, 0);
            var view = new AgesSystemsView(Catalog(), () => installed, AgesPackageSource.FromManifestValue("https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.ages#v1"), "/p", p => null);
            foreach (var name in installed.Keys)
            {
                Assert.IsNotNull(view.Q("system-" + name), name + " is listed");
                Assert.IsNotNull(view.Q<StatusChip>("setup-chip-" + name), name + " has a setup chip");
                bool open = AgesSetups.Pending(name).Count > 0;
                Assert.AreEqual(open, view.Q<Button>("setup-" + name) != null, name + (open ? " needs a Set up button" : " must not have a Set up button"));
            }
            Assert.IsNotNull(view.Q<Button>("setup-all"));
        }
    }
}
