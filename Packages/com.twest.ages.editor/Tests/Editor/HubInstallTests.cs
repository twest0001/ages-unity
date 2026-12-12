// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit.Tests
{
    /// <summary>Catalog, dependency ordering, #ref handling and the install job, with the Package Manager mocked.</summary>
    public sealed class HubInstallTests
    {
        sealed class MockClient : IPackageClient
        {
            public List<string> Added, Removed;
            public int Calls;
            public bool Succeed = true;
            public string Error;
            public int PollsBeforeDone = 2;
            sealed class Op : IPackageOperation
            {
                public MockClient C; public int Polls;
                public bool IsDone => ++Polls > C.PollsBeforeDone;
                public bool Succeeded => C.Succeed;
                public string Error => C.Error;
            }
            public IPackageOperation AddAndRemove(IReadOnlyList<string> add, IReadOnlyList<string> remove)
            {
                Calls++;
                Added = add.ToList();
                Removed = remove.ToList();
                return new Op { C = this };
            }
        }

        static AgesCatalog Small()
        {
            CatalogEntry E(string n, string cat, params string[] deps) => new CatalogEntry
            { name = n, displayName = "AGES " + n, description = "d " + n, category = cat, version = "0.1.0", dependencies = deps };
            return new AgesCatalog(new[]
            {
                E("com.twest.ages", "Core"), E("com.twest.ages.editor", "Core", "com.twest.ages"),
                E("com.twest.ages.physics", "Physics", "com.twest.ages", "com.twest.ages.editor"),
                E("com.twest.ages.anim", "Animation", "com.twest.ages", "com.twest.ages.editor"),
                E("com.twest.ages.destruct", "Physics", "com.twest.ages", "com.twest.ages.editor", "com.twest.ages.physics"),
                E("com.twest.ages.physanim", "Animation", "com.twest.ages.physics", "com.twest.ages.anim", "com.twest.ages"),
            });
        }

        static Dictionary<string, InstalledPackage> Installed(params string[] names) =>
            names.ToDictionary(n => n, n => new InstalledPackage { Name = n, Version = "0.1.0", Source = PackageSourceKind.Git });

        static readonly string Core = "com.twest.ages", Editor = "com.twest.ages.editor";
        const string Url = "https://github.com/twest0001/ages-unity.git?path=Packages/";

        // ---- catalog ----

        [Test]
        public void ShippedCatalogLoadsAndIsConsistent()
        {
            var c = AgesCatalog.LoadShipped();
            Assert.Greater(c.Entries.Count, 40);
            Assert.IsTrue(c.Contains(Core) && c.Contains(Editor));
            foreach (var e in c.Entries)
            {
                Assert.IsNotEmpty(e.displayName, e.name);
                Assert.IsNotEmpty(e.description, e.name);
                Assert.IsNotEmpty(e.category, e.name);
                Assert.IsTrue(Version.TryParse(e.version, out _), e.name + " version " + e.version);
                foreach (string d in e.dependencies) Assert.IsTrue(c.Contains(d), $"{e.name} depends on {d}, which is not in the catalog");
                StringAssert.DoesNotContain("royalt", e.description.ToLowerInvariant(), e.name);
                Assert.IsNotEmpty(e.gettingStarted, e.name + " has no Getting started text");
                StringAssert.StartsWith("https://", e.docsUrl, e.name);
                StringAssert.EndsWith(e.docsPath, e.docsUrl, e.name);
                // A package sample may also name a menu command: the imported code adds it and it builds the sample scene.
                if (!string.IsNullOrEmpty(e.sampleMenu)) StringAssert.StartsWith("Tools/AGES/", e.sampleMenu, e.name);
            }
            CollectionAssert.IsNotEmpty(c.Categories.ToList());
        }

        [Test]
        public void SamplesAreOnlyOfferedForInstalledSystemsThatHaveOne()
        {
            var c = AgesCatalog.LoadShipped();
            var cloth = c.Find("com.twest.ages.cloth");
            Assert.IsTrue(cloth.hasSamples);
            Assert.IsTrue(AgesSamples.Available(cloth, new InstalledPackage { Name = cloth.name, Version = cloth.version }));
            Assert.IsFalse(AgesSamples.Available(cloth, null), "a system that is not installed has no sample button");
            Assert.IsFalse(AgesSamples.Available(c.Find(Core), new InstalledPackage { Name = Core, Version = "0.1.0" }), "core has no sample");
        }

        [Test]
        public void ShippedCatalogMatchesThePackagesOfThisProject()
        {
            string packages = Path.GetFullPath("Packages");
            var folders = Directory.Exists(packages) ? Directory.GetDirectories(packages, "com.twest.*").Where(d => File.Exists(Path.Combine(d, "package.json"))).ToList() : new List<string>();
            if (folders.Count < 5) Assert.Ignore("The AGES packages are not embedded in this project; the catalog is checked by scripts/gen_hub_catalog.py --check.");
            var c = AgesCatalog.LoadShipped();
            foreach (string f in folders)
            {
                var j = JsonUtility.FromJson<PackageJson>(File.ReadAllText(Path.Combine(f, "package.json")));
                var e = c.Find(j.name);
                Assert.IsNotNull(e, j.name + " is missing from AgesCatalog.json; run: python3 -I scripts/gen_hub_catalog.py");
                Assert.AreEqual(j.version, e.version, j.name + " version differs; regenerate the catalog");
                Assert.AreEqual(j.displayName, e.displayName, j.name);
            }
            Assert.AreEqual(folders.Count, c.Entries.Count, "the catalog lists a package that does not exist here");
        }

        [Serializable] sealed class PackageJson { public string name, version, displayName; }

        // ---- dependency order ----

        [Test]
        public void DependenciesComeFirstAndInstalledOnesAreSkipped()
        {
            var c = Small();
            var src = AgesPackageSource.FromManifestValue(Url + Core);
            var plan = AgesInstaller.PlanInstall(c, new[] { "com.twest.ages.physanim" }, Installed(Core, Editor), src, "/p");
            Assert.IsTrue(plan.Ok, plan.Error);
            CollectionAssert.AreEqual(new[] { "com.twest.ages.anim", "com.twest.ages.physics", "com.twest.ages.physanim" }, plan.AddNames);
            CollectionAssert.AreEqual(new[] { Url + "com.twest.ages.anim", Url + "com.twest.ages.physics", Url + "com.twest.ages.physanim" }, plan.AddIds);

            var again = AgesInstaller.PlanInstall(c, new[] { "com.twest.ages.physanim" }, Installed(Core, Editor, "com.twest.ages.physics"), src, "/p");
            CollectionAssert.AreEqual(new[] { "com.twest.ages.anim", "com.twest.ages.physanim" }, again.AddNames);

            var done = AgesInstaller.PlanInstall(c, new[] { "com.twest.ages.physics" }, Installed(Core, Editor, "com.twest.ages.physics"), src, "/p");
            Assert.IsTrue(done.IsEmpty && done.Ok);
        }

        [Test]
        public void EverySystemOfTheShippedCatalogInstallsInDependencyOrder()
        {
            var c = AgesCatalog.LoadShipped();
            var src = AgesPackageSource.FromManifestValue(Url + Core);
            foreach (var e in c.Entries.Where(x => !x.IsCore))
            {
                var plan = AgesInstaller.PlanInstall(c, new[] { e.name }, Installed(Core, Editor), src, "/p");
                Assert.IsTrue(plan.Ok, e.name + ": " + plan.Error);
                Assert.AreEqual(e.name, plan.AddNames.Last(), e.name + " is installed last");
                for (int i = 0; i < plan.AddNames.Count; i++)
                    foreach (string d in c.Find(plan.AddNames[i]).dependencies.Where(d => d != Core && d != Editor))
                        Assert.Less(plan.AddNames.IndexOf(d), i, $"{plan.AddNames[i]} before its dependency {d}");
            }
        }

        [Test]
        public void InstallAllOfSeveralSystemsKeepsOneEntryPerPackage()
        {
            var c = Small();
            var src = AgesPackageSource.FromManifestValue(Url + Core);
            var plan = AgesInstaller.PlanInstall(c, new[] { "com.twest.ages.destruct", "com.twest.ages.physanim", "com.twest.ages.physics" }, Installed(Core, Editor), src, "/p");
            CollectionAssert.AreEqual(new[] { "com.twest.ages.anim", "com.twest.ages.destruct", "com.twest.ages.physics", "com.twest.ages.physanim" }.OrderBy(x => plan.AddNames.IndexOf(x)), plan.AddNames);
            Assert.AreEqual(plan.AddNames.Count, plan.AddNames.Distinct().Count());
            Assert.Less(plan.AddNames.IndexOf("com.twest.ages.physics"), plan.AddNames.IndexOf("com.twest.ages.destruct"));
        }

        [Test]
        public void CycleAndUnknownPackageFailTheirPlan()
        {
            var cyc = new AgesCatalog(new[]
            {
                new CatalogEntry { name = "a", displayName = "A", category = "X", version = "1.0.0", dependencies = new[] { "b" } },
                new CatalogEntry { name = "b", displayName = "B", category = "X", version = "1.0.0", dependencies = new[] { "a" } },
            });
            var src = AgesPackageSource.FromManifestValue(Url + Core);
            var plan = AgesInstaller.PlanInstall(cyc, new[] { "a" }, Installed(), src, "/p");
            StringAssert.Contains("Circular", plan.Error);
            plan = AgesInstaller.PlanInstall(Small(), new[] { "com.twest.ages.nothing" }, Installed(), src, "/p");
            StringAssert.Contains("not in the AGES catalog", plan.Error);
        }

        // ---- #ref and source handling ----

        [Test]
        public void GitRefIsCopiedToEverySystem()
        {
            foreach (string r in new[] { "v0.1.0", "0123abcd4567", "release/1.x", "main" })
            {
                var src = AgesPackageSource.FromManifestValue(Url + Core + "#" + r);
                Assert.AreEqual(PackageSourceKind.Git, src.Kind);
                Assert.AreEqual(r, src.Ref);
                Assert.AreEqual(Url + "com.twest.ages.vehicles#" + r, src.IdentifierFor("com.twest.ages.vehicles", "0.1.0"));
            }
            var plan = AgesInstaller.PlanInstall(Small(), new[] { "com.twest.ages.destruct" }, Installed(Core, Editor),
                AgesPackageSource.FromManifestValue(Url + Core + "#v0.1.0"), "/p");
            CollectionAssert.AreEqual(new[] { Url + "com.twest.ages.physics#v0.1.0", Url + "com.twest.ages.destruct#v0.1.0" }, plan.AddIds);
        }

        [Test]
        public void GitWithoutRefHasNoHashAndOtherRepositoriesAreKept()
        {
            Assert.AreEqual(Url + "com.twest.ages.sky", AgesPackageSource.FromManifestValue(Url + Core).IdentifierFor("com.twest.ages.sky", "0.1.0"));
            Assert.AreEqual("https://example.org/fork.git?path=/Packages/com.twest.ages.sky#abc",
                AgesPackageSource.FromManifestValue("https://example.org/fork.git?path=/Packages/com.twest.ages#abc").IdentifierFor("com.twest.ages.sky", "0.1.0"));
            Assert.AreEqual("https://example.org/mono.git?path=libs/Packages/com.twest.ages.sky#v1&x=1".Replace("&x=1", ""),
                AgesPackageSource.FromManifestValue("https://example.org/mono.git?path=libs/Packages/com.twest.ages#v1").IdentifierFor("com.twest.ages.sky", "0.1.0"));
        }

        [Test]
        public void LocalFolderStaysNextToCore()
        {
            var rel = AgesPackageSource.FromManifestValue("file:../../repo/Packages/com.twest.ages");
            Assert.AreEqual(PackageSourceKind.Local, rel.Kind);
            Assert.AreEqual("file:../../repo/Packages/com.twest.ages.cloth", rel.IdentifierFor("com.twest.ages.cloth", "0.1.0"));
            Assert.AreEqual(Path.GetFullPath("/proj/Packages/../../repo/Packages/com.twest.ages.cloth"), rel.FolderFor("com.twest.ages.cloth", "/proj/Packages"));
            var abs = AgesPackageSource.FromManifestValue("file:/opt/ages-demo/Packages/com.twest.ages");
            Assert.AreEqual("file:/opt/ages-demo/Packages/com.twest.ages.cloth", abs.IdentifierFor("com.twest.ages.cloth", "0.1.0"));
            Assert.AreEqual(Path.GetFullPath("/opt/ages-demo/Packages/com.twest.ages.cloth"), abs.FolderFor("com.twest.ages.cloth", "/proj/Packages"));
        }

        [Test]
        public void LocalInstallFailsClearlyWhenTheFolderIsMissing()
        {
            var src = AgesPackageSource.FromManifestValue("file:/x/Packages/com.twest.ages");
            var plan = AgesInstaller.PlanInstall(Small(), new[] { "com.twest.ages.physics" }, Installed(Core, Editor), src, "/p", folderExists: f => false);
            StringAssert.Contains("next to core", plan.Error);
            plan = AgesInstaller.PlanInstall(Small(), new[] { "com.twest.ages.physics" }, Installed(Core, Editor), src, "/p", folderExists: f => true);
            Assert.IsTrue(plan.Ok);
            Assert.AreEqual("file:/x/Packages/com.twest.ages.physics", plan.AddIds[0]);
        }

        [Test]
        public void EmbeddedCoreAddsSiblingsFromThePackagesFolder()
        {
            var src = AgesPackageSource.Embedded();
            Assert.AreEqual("file:com.twest.ages.physics", src.IdentifierFor("com.twest.ages.physics", "0.1.0"));
            Assert.AreEqual(Path.GetFullPath("/proj/Packages/com.twest.ages.physics"), src.FolderFor("com.twest.ages.physics", "/proj/Packages"));
        }

        [Test]
        public void RegistryAndUnknownSources()
        {
            var reg = AgesPackageSource.FromManifestValue("0.1.0");
            Assert.AreEqual("com.twest.ages.sky@0.2.0", reg.IdentifierFor("com.twest.ages.sky", "0.2.0"));
            var bad = AgesPackageSource.FromManifestValue("https://example.org/x.git");
            Assert.AreEqual(PackageSourceKind.Unknown, bad.Kind);
            var plan = AgesInstaller.PlanInstall(Small(), new[] { "com.twest.ages.physics" }, Installed(Core, Editor), bad, "/p");
            StringAssert.Contains("?path=", plan.Error);
        }

        [Test]
        public void ManifestValueIsReadFromJson()
        {
            string f = Path.Combine(Path.GetTempPath(), "ages-hub-test-manifest-" + Guid.NewGuid().ToString("N") + ".json");
            File.WriteAllText(f, "{ \"dependencies\": { \"com.twest.ages.editor\": \"file:/a/b/com.twest.ages.editor\", \"com.twest.ages\": \"" + Url + Core + "#v1\" } }");
            try { Assert.AreEqual(Url + Core + "#v1", AgesPackageSource.ManifestValue(f, Core)); Assert.IsNull(AgesPackageSource.ManifestValue(f, "nope")); }
            finally { File.Delete(f); }
        }

        // ---- removal ----

        [Test]
        public void RemoveListsDependentsAndProtectsCore()
        {
            var c = Small();
            var inst = Installed(Core, Editor, "com.twest.ages.physics", "com.twest.ages.destruct", "com.twest.ages.physanim", "com.twest.ages.anim");
            var deps = AgesInstaller.Dependents(c, inst, "com.twest.ages.physics");
            CollectionAssert.AreEquivalent(new[] { "com.twest.ages.destruct", "com.twest.ages.physanim" }, deps);
            CollectionAssert.AreEquivalent(new[] { "com.twest.ages.physanim" }, AgesInstaller.Dependents(c, inst, "com.twest.ages.anim"));
            Assert.IsEmpty(AgesInstaller.Dependents(c, Installed(Core, Editor, "com.twest.ages.physics"), "com.twest.ages.physics"));

            var plan = AgesInstaller.PlanRemove(c, "com.twest.ages.physics", inst, true);
            Assert.IsTrue(plan.Ok);
            Assert.AreEqual("com.twest.ages.physics", plan.RemoveNames.Last());
            Assert.AreEqual(3, plan.RemoveNames.Count);
            Assert.AreEqual(1, AgesInstaller.PlanRemove(c, "com.twest.ages.physics", inst, false).RemoveNames.Count);

            Assert.IsFalse(AgesInstaller.PlanRemove(c, Core, inst, true).Ok);
            Assert.IsFalse(AgesInstaller.PlanRemove(c, Editor, inst, true).Ok);
            Assert.IsFalse(AgesInstaller.PlanRemove(c, "com.twest.ages.cloth", inst, true).Ok);
        }

        [Test]
        public void EmbeddedPackagesAreNeverRemoved()
        {
            var inst = Installed(Core, Editor, "com.twest.ages.physics");
            inst["com.twest.ages.physics"].Source = PackageSourceKind.Embedded;
            var plan = AgesInstaller.PlanRemove(Small(), "com.twest.ages.physics", inst, true);
            StringAssert.Contains("delete the folder", plan.Error);
            Assert.IsEmpty(plan.RemoveNames);
        }

        [Test]
        public void VersionComparison()
        {
            Assert.IsTrue(AgesInstaller.UpdateAvailable("0.1.0", "0.1.1"));
            Assert.IsTrue(AgesInstaller.UpdateAvailable("0.9.0", "0.10.0"));
            Assert.IsFalse(AgesInstaller.UpdateAvailable("0.1.0", "0.1.0"));
            Assert.IsFalse(AgesInstaller.UpdateAvailable("1.0.0", "0.9.9"));
            Assert.IsFalse(AgesInstaller.UpdateAvailable("0.1.0-preview.2", "0.1.0"));
        }

        // ---- the job, with the client mocked ----

        [Test]
        public void JobPassesTheOrderedPlanInOneCallAndFinishes()
        {
            var c = Small();
            var plan = AgesInstaller.PlanInstall(c, new[] { "com.twest.ages.physanim" }, Installed(Core, Editor), AgesPackageSource.FromManifestValue(Url + Core + "#v9"), "/p");
            var client = new MockClient();
            var job = new InstallJob(c, plan, client);
            job.Start();
            Assert.AreEqual(InstallJob.State.Running, job.Status);
            Assert.AreEqual(1, client.Calls);
            CollectionAssert.AreEqual(plan.AddIds, client.Added);
            Assert.IsEmpty(client.Removed);
            Assert.IsTrue(job.Tick());
            Assert.IsTrue(job.Tick());
            Assert.IsFalse(job.Tick());
            Assert.AreEqual(InstallJob.State.Succeeded, job.Status);
            StringAssert.Contains("AGES com.twest.ages.anim", job.Description);
        }

        [Test]
        public void JobExplainsMissingGitAndNetworkFailures()
        {
            var c = Small();
            var plan = AgesInstaller.PlanInstall(c, new[] { "com.twest.ages.physics" }, Installed(Core, Editor), AgesPackageSource.FromManifestValue(Url + Core), "/p");
            var git = new MockClient { Succeed = false, Error = "Cannot perform upm operation: Unable to add package [x]: No 'git' executable was found. Please install Git on your system then restart Unity and Unity Hub", PollsBeforeDone = 0 };
            var job = new InstallJob(c, plan, git); job.Start(); job.Tick();
            Assert.AreEqual(InstallJob.State.Failed, job.Status);
            StringAssert.Contains("Git is not installed", job.Error);
            StringAssert.Contains("No 'git' executable", job.RawError);

            var net = new MockClient { Succeed = false, Error = "fatal: unable to access 'https://github.com/x/': Could not resolve host: github.com", PollsBeforeDone = 0 };
            job = new InstallJob(c, plan, net); job.Start(); job.Tick();
            StringAssert.Contains("network", job.Error);
            StringAssert.Contains("Could not resolve host", job.Error);
        }

        [Test]
        public void FailedPlanNeverCallsTheClient()
        {
            var client = new MockClient();
            var plan = AgesInstaller.PlanInstall(Small(), new[] { "nope" }, Installed(), AgesPackageSource.Default(), "/p");
            var job = new InstallJob(Small(), plan, client);
            job.Start();
            Assert.AreEqual(InstallJob.State.Failed, job.Status);
            Assert.AreEqual(0, client.Calls);
        }

        [Test]
        public void RemovePlanPassesNamesToRemove()
        {
            var c = Small();
            var inst = Installed(Core, Editor, "com.twest.ages.physics", "com.twest.ages.destruct");
            var client = new MockClient { PollsBeforeDone = 0 };
            var job = new InstallJob(c, AgesInstaller.PlanRemove(c, "com.twest.ages.physics", inst, true), client);
            job.Start(); job.Tick();
            Assert.AreEqual(InstallJob.State.Succeeded, job.Status);
            CollectionAssert.AreEqual(new[] { "com.twest.ages.destruct", "com.twest.ages.physics" }, client.Removed);
            Assert.IsEmpty(client.Added);
        }

        // ---- the view ----

        [Test]
        public void ViewFiltersAndRunsPlans()
        {
            var c = Small();
            var inst = Installed(Core, Editor, "com.twest.ages.physics");
            inst["com.twest.ages.physics"].Version = "0.0.9"; // older than the catalog: update available
            var plans = new List<InstallPlan>();
            var view = new AgesSystemsView(c, () => inst, AgesPackageSource.FromManifestValue(Url + Core + "#v1"), "/p", p => { plans.Add(p); return null; });
            CollectionAssert.AreEqual(new[] { "com.twest.ages.anim", "com.twest.ages.destruct", "com.twest.ages.physanim", "com.twest.ages.physics" }.OrderBy(x => x), view.VisibleNames.OrderBy(x => x));
            var install = view.Query<UnityEngine.UIElements.Button>().Where(b => b.text == "Install").ToList();
            Assert.AreEqual(3, install.Count);
            var update = view.Query<UnityEngine.UIElements.Button>().Where(b => b.text == "Update").ToList();
            Assert.AreEqual(1, update.Count);
            var destruct = view.Q("system-com.twest.ages.destruct").Query<UnityEngine.UIElements.Button>().Where(b => b.text == "Install").First();
            Invoke(destruct);
            Assert.AreEqual(1, plans.Count);
            CollectionAssert.AreEqual(new[] { Url + "com.twest.ages.destruct#v1" }, plans[0].AddIds);
        }

        /// <summary>Fires a button's click handlers the way a click would (UI Toolkit has no public way without a panel).</summary>
        static void Invoke(UnityEngine.UIElements.Button b)
        {
            var f = typeof(UnityEngine.UIElements.Clickable).GetField("clicked", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
            var d = f?.GetValue(b.clickable) as Delegate;
            Assert.IsNotNull(d, "Clickable.clicked backing field not found; adjust the test helper for this Unity version");
            d.DynamicInvoke();
        }
    }
}
