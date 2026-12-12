// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Credits.EditorTools;
using Ages.EditorKit;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Credits.Tests
{
    public sealed class LicenceParseTests
    {
        [TestCase("CC0 Public Domain", "CC0-1.0")]
        [TestCase("cc0", "CC0-1.0")]
        [TestCase("CC Attribution", "CC-BY-4.0")]
        [TestCase("CC Attribution-ShareAlike", "CC-BY-SA-4.0")]
        [TestCase("CC Attribution-NoDerivs", "CC-BY-ND-4.0")]
        [TestCase("CC Attribution-NonCommercial", "CC-BY-NC-4.0")]
        [TestCase("CC Attribution-NonCommercial-ShareAlike", "CC-BY-NC-SA-4.0")]
        [TestCase("CC Attribution-NonCommercial-NoDerivs", "CC-BY-NC-ND-4.0")]
        [TestCase("by-nc-sa", "CC-BY-NC-SA-4.0")]
        [TestCase("https://creativecommons.org/licenses/by/3.0/", "CC-BY-3.0")]
        [TestCase("https://creativecommons.org/licenses/by-sa/4.0/", "CC-BY-SA-4.0")]
        [TestCase("Unity Asset Store EULA", "UNITY-ASSET-STORE-EULA")]
        [TestCase("Fab Standard License", "FAB-STANDARD")]
        [TestCase("Standard", "SKETCHFAB-STANDARD")]
        [TestCase("Editorial", "SKETCHFAB-EDITORIAL")]
        [TestCase("", "UNKNOWN")]
        [TestCase("   ", "UNKNOWN")]
        [TestCase("some studio contract", "CUSTOM")]
        [TestCase("fabric pack", "CUSTOM")]
        public void ParsesWhatSourcesPrint(string text, string expected) => Assert.AreEqual(expected, LicenceCatalog.Parse(text));

        [Test]
        public void FlagsFollowTheId()
        {
            Assert.IsTrue(LicenceCatalog.Get("CC-BY-4.0").RequiresCredit);
            Assert.IsFalse(LicenceCatalog.Get("CC-BY-4.0").NonCommercial);
            Assert.IsTrue(LicenceCatalog.Get("CC-BY-NC-SA-4.0").NonCommercial);
            Assert.IsTrue(LicenceCatalog.Get("CC-BY-NC-SA-4.0").ShareAlike);
            Assert.IsTrue(LicenceCatalog.Get("CC-BY-ND-3.0").NoDerivatives);
            Assert.IsFalse(LicenceCatalog.Get("CC0-1.0").RequiresCredit);
            Assert.IsFalse(LicenceCatalog.Get("UNKNOWN").Known);
            Assert.IsTrue(LicenceCatalog.Get("SKETCHFAB-EDITORIAL").NonCommercial);
            Assert.AreEqual("https://creativecommons.org/licenses/by-nc-sa/4.0/", LicenceCatalog.Get("CC-BY-NC-SA-4.0").Url);
        }

        [Test]
        public void EveryOfferedIdHasAnInfoAndASnapshot()
        {
            foreach (string id in LicenceCatalog.Ids)
            {
                Assert.AreEqual(id, LicenceCatalog.Get(id).Id);
                StringAssert.Contains(id, LicenceCatalog.Snapshot(id, new DateTime(2026, 1, 2)));
            }
        }
    }

    public sealed class LicenceCheckerTests
    {
        static LicenceRecord Rec(string name, string licence, string author = "Someone", params string[] paths) =>
            new LicenceRecord { name = name, licenceId = licence, author = author, source = "Test", licenceText = "text", paths = paths.ToList() };

        static List<LicenceProblem> Check(LicenceFile f, Func<string, bool> exists = null, string credits = null) =>
            LicenceChecker.Check(f, exists ?? (_ => true), _ => Array.Empty<string>(), credits ?? CreditsGenerator.Markdown(f));

        static LicenceFile File1(params LicenceRecord[] r) => new LicenceFile { records = r.ToList() };

        [Test]
        public void CleanProjectHasNoProblems() =>
            Assert.IsEmpty(Check(File1(Rec("Crate", "CC0-1.0", "A"), Rec("Rock", "CC-BY-4.0", "B"))));

        [Test]
        public void UnknownLicenceIsAnError()
        {
            var p = Check(File1(Rec("Crate", "UNKNOWN"))).Single(x => x.Code == LicenceProblemCode.UnknownLicence);
            Assert.AreEqual(AgesSeverity.Error, p.Severity);
        }

        [Test]
        public void NonCommercialFailsAPaidGameAndWarnsInAFreeOne()
        {
            var f = File1(Rec("Tree", "CC-BY-NC-4.0"));
            Assert.AreEqual(AgesSeverity.Error, Check(f).Single(x => x.Code == LicenceProblemCode.NonCommercial).Severity);
            f.settings.commercialGame = false;
            Assert.AreEqual(AgesSeverity.Warning, Check(f).Single(x => x.Code == LicenceProblemCode.NonCommercial).Severity);
        }

        [Test]
        public void CreditLicenceNeedsAnAuthor()
        {
            var p = Check(File1(Rec("Tree", "CC-BY-4.0", ""))).Single(x => x.Code == LicenceProblemCode.MissingAuthor);
            Assert.AreEqual(AgesSeverity.Error, p.Severity);
            var r = Rec("Tree", "CC-BY-4.0", "");
            r.creditText = "Tree by Me";
            Assert.IsEmpty(Check(File1(r)).Where(x => x.Code == LicenceProblemCode.MissingAuthor));
        }

        [Test]
        public void NoDerivativesAndShareAlikeWarn()
        {
            var codes = Check(File1(Rec("A", "CC-BY-ND-4.0"), Rec("B", "CC-BY-SA-4.0"))).Select(x => x.Code).ToList();
            CollectionAssert.Contains(codes, LicenceProblemCode.NoDerivatives);
            CollectionAssert.Contains(codes, LicenceProblemCode.ShareAlike);
        }

        [Test]
        public void StaleCreditsFileIsFlaggedOnlyWhenACreditIsNeeded()
        {
            var needs = File1(Rec("Rock", "CC-BY-4.0", "B"));
            Assert.IsTrue(Check(needs, null, "old text").Any(x => x.Code == LicenceProblemCode.CreditsOutOfDate));
            var free = File1(Rec("Crate", "CC0-1.0", "A"));
            Assert.IsFalse(Check(free, null, "old text").Any(x => x.Code == LicenceProblemCode.CreditsOutOfDate));
        }

        [Test]
        public void MissingFilesAndMissingLicenceTextAreReported()
        {
            var r = Rec("Crate", "CC0-1.0", "A", "Assets/Gone");
            r.licenceText = "";
            var p = Check(File1(r), path => false);
            Assert.IsTrue(p.Any(x => x.Code == LicenceProblemCode.FilesMissing));
            Assert.IsTrue(p.Any(x => x.Code == LicenceProblemCode.NoLicenceText));
        }

        [Test]
        public void FolderWithoutARecordIsUnrecorded()
        {
            var f = File1(Rec("Crate", "CC0-1.0", "A", "Assets/Lib/Crate"));
            f.settings.scanFolders = new List<string> { "Assets/Lib" };
            var p = LicenceChecker.Check(f, _ => true, root => new[] { "Assets/Lib/Crate", "Assets/Lib/Barrel" }, CreditsGenerator.Markdown(f));
            var un = p.Single(x => x.Code == LicenceProblemCode.Unrecorded);
            Assert.AreEqual("Assets/Lib/Barrel", un.Path);
        }
    }

    public sealed class CreditsGeneratorTests
    {
        static LicenceFile Sample()
        {
            var f = new LicenceFile();
            f.settings.gameName = "Test Game";
            f.records.Add(new LicenceRecord { id = "b", name = "Crate", author = "Alice", licenceId = "CC0-1.0", source = "Poly Haven", sourceUrl = "https://polyhaven.com/a/crate" });
            f.records.Add(new LicenceRecord { id = "a", name = "Rock", author = "Bob", licenceId = "CC-BY-4.0", source = "Sketchfab", sourceUrl = "https://sketchfab.com/x" });
            f.records.Add(new LicenceRecord { id = "c", name = "Tool", licenceId = "OWN" });
            f.records.Add(new LicenceRecord { id = "d", name = "Scaffold", licenceId = "CC-BY-4.0", author = "Z", inGame = false });
            return f;
        }

        [Test]
        public void CreditRequiredComesFirstAndOwnAndHiddenAreLeftOut()
        {
            string md = CreditsGenerator.Markdown(Sample());
            StringAssert.StartsWith("# Test Game credits", md);
            Assert.Less(md.IndexOf("Rock"), md.IndexOf("Crate"));
            StringAssert.Contains("\"Rock\" by Bob (Creative Commons Attribution 4.0)", md);
            StringAssert.DoesNotContain("Tool", md);
            StringAssert.DoesNotContain("Scaffold", md);
            StringAssert.Contains("Powered by Poly Haven", md);
        }

        [Test]
        public void OutputIsDeterministic() => Assert.AreEqual(CreditsGenerator.Markdown(Sample()), CreditsGenerator.Markdown(Sample()));

        [Test]
        public void CreditTextOverridesTheLine()
        {
            var f = Sample();
            f.records[1].creditText = "Rock model by Bob the Builder";
            StringAssert.Contains("Rock model by Bob the Builder", CreditsGenerator.InGame(f));
        }

        [Test]
        public void InGameTextHasNoLinks()
        {
            string t = CreditsGenerator.InGame(Sample());
            StringAssert.DoesNotContain("http", t);
            StringAssert.Contains("Art and audio", t);
        }
    }

    public sealed class LicenceStoreTests
    {
        const string Folder = "Assets/AGES_CreditsTest";

        [SetUp]
        public void SetUp()
        {
            LicenceStore.FolderOverride = Folder + "/Credits";
        }

        [TearDown]
        public void TearDown()
        {
            LicenceStore.FolderOverride = null;
            AssetDatabase.DeleteAsset(Folder);
        }

        [Test]
        public void RecordsRoundTripAndUpdateBySourceAsset()
        {
            var file = new LicenceFile();
            file.settings.writeRootCredits = false;
            LicenceStore.Save(file);
            var r = LicenceStore.AddOrUpdate(new LicenceRecord { name = "Crate", source = "Poly Haven", assetId = "wooden_crate_01", author = "Alice",
                licenceId = "CC0-1.0", paths = { "Assets/X/Crate" } });
            Assert.IsNotEmpty(r.licenceText, "licence text snapshot is saved");
            Assert.IsNotEmpty(r.importedUtc);
            var again = LicenceStore.AddOrUpdate(new LicenceRecord { name = "Crate renamed", source = "Poly Haven", assetId = "wooden_crate_01", licenceId = "CC0-1.0" });
            Assert.AreEqual(r.id, again.id, "same source asset updates the record");
            var loaded = LicenceStore.Load();
            Assert.AreEqual(1, loaded.records.Count);
            Assert.AreEqual("Crate renamed", loaded.records[0].name);
            Assert.IsNotNull(LicenceStore.Load().records.FirstOrDefault(x => x.id == r.id));
        }

        [Test]
        public void SavingWritesTheCreditsFiles()
        {
            var file = new LicenceFile();
            file.settings.writeRootCredits = false;
            LicenceStore.Save(file);
            LicenceStore.AddOrUpdate(new LicenceRecord { name = "Rock", author = "Bob", licenceId = "CC-BY-4.0", source = "Sketchfab" });
            string md = Path.Combine(LicenceStore.ProjectRoot, LicenceStore.Folder, CreditsGenerator.MarkdownName);
            Assert.IsTrue(File.Exists(md));
            StringAssert.Contains("Rock", File.ReadAllText(md));
            Assert.IsNotNull(AssetDatabase.LoadAssetAtPath<TextAsset>(LicenceStore.Folder + "/" + CreditsGenerator.InGameName));
            Assert.IsFalse(LicenceChecker.CheckProject().Any(p => p.Code == LicenceProblemCode.CreditsOutOfDate));
        }

        [Test]
        public void FindForAssetUsesFolderPaths()
        {
            var file = new LicenceFile();
            file.settings.writeRootCredits = false;
            LicenceStore.Save(file);
            LicenceStore.AddOrUpdate(new LicenceRecord { name = "Crate", licenceId = "CC0-1.0", paths = { "Assets/X/Crate" } });
            Assert.IsNotNull(LicenceStore.FindForAsset("Assets/X/Crate/crate.fbx"));
            Assert.IsNull(LicenceStore.FindForAsset("Assets/X/Crate2/crate.fbx"));
        }
    }

    public sealed class CreditsRollTests
    {
        [Test]
        public void TextComesFromTheAsset()
        {
            var go = new GameObject("roll");
            try
            {
                var roll = go.AddComponent<CreditsRoll>();
                Assert.AreEqual("", roll.Text);
                roll.credits = new TextAsset("Hello credits");
                Assert.AreEqual("Hello credits", roll.Text);
            }
            finally { UnityEngine.Object.DestroyImmediate(go); }
        }
    }
}
