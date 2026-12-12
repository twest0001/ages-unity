// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using NUnit.Framework;
using UnityEngine.UIElements;

namespace Ages.EditorKit.Tests
{
    /// <summary>GitHub update checks with a fake remote: no network, no Package Manager.</summary>
    public sealed class HubUpdateTests
    {
        sealed class FakeRemote : IAgesRemote
        {
            public RemoteInfo Info;
            public int Calls;
            public Task<RemoteInfo> FetchAsync() { Calls++; return Task.FromResult(Info); }
        }

        static string H(int n) => n.ToString("x").PadLeft(40, '0');
        const string Url = "https://github.com/twest0001/ages-unity.git?path=Packages/";

        static RemoteInfo Remote(int count)
        {
            var r = new RemoteInfo();
            for (int i = count; i >= 1; i--) r.Commits.Add(new RemoteCommit { Sha = H(i), Subject = "Change " + i });
            return r;
        }

        static AgesCatalog Catalog()
        {
            CatalogEntry E(string n) => new CatalogEntry { name = n, displayName = "AGES " + n, description = "d", category = "Physics", version = "0.1.0" };
            return new AgesCatalog(new[] { E("com.twest.ages"), E("com.twest.ages.physics"), E("com.twest.ages.anim"), E("com.twest.ages.vehicles") });
        }

        static InstalledPackage Git(string name, int hash, string suffix = "") => new InstalledPackage
        {
            Name = name, Version = "0.1.0", Source = PackageSourceKind.Git, GitHash = H(hash), ManifestValue = Url + name + suffix, RepositoryUrl = Url + name,
        };

        static Dictionary<string, InstalledPackage> Set(params InstalledPackage[] p) => p.ToDictionary(x => x.Name);

        [Test]
        public void ComparesLockedHashWithHeadAndListsTheCommitsBetween()
        {
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(Git("com.twest.ages", 7), Git("com.twest.ages.physics", 10)), Remote(10), DateTime.UtcNow);
            Assert.AreEqual(UpdateState.Available, r.Find("com.twest.ages").State);
            Assert.AreEqual(UpdateState.UpToDate, r.Find("com.twest.ages.physics").State);
            Assert.AreEqual(1, r.AvailableCount);
            CollectionAssert.AreEqual(new[] { "Change 10", "Change 9", "Change 8" }, r.Notes);
            Assert.IsFalse(r.NotesTruncated);
            Assert.AreEqual(H(10), r.Head);
        }

        [Test]
        public void ReleaseNotesCoverTheOldestLockedPackage()
        {
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(Git("com.twest.ages", 9), Git("com.twest.ages.physics", 4)), Remote(10), DateTime.UtcNow);
            Assert.AreEqual(2, r.AvailableCount);
            Assert.AreEqual(6, r.Notes.Count);
        }

        [Test]
        public void ALockedHashOutsideTheRecentListGivesTruncatedNotes()
        {
            var info = Remote(30);
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(Git("com.twest.ages", 999)), info, DateTime.UtcNow);
            Assert.AreEqual(1, r.AvailableCount);
            Assert.IsTrue(r.NotesTruncated);
            Assert.AreEqual(15, r.Notes.Count);
        }

        [Test]
        public void LocalEmbeddedRegistryAndPinnedPackagesAreSkippedWithANote()
        {
            var local = new InstalledPackage { Name = "com.twest.ages.anim", Version = "0.1.0", Source = PackageSourceKind.Local };
            var emb = new InstalledPackage { Name = "com.twest.ages.vehicles", Version = "0.1.0", Source = PackageSourceKind.Embedded };
            var pinned = Git("com.twest.ages.physics", 3, "#v0.1.0");
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(local, emb, pinned, Git("com.twest.ages", 3, "#main")), Remote(10), DateTime.UtcNow);
            foreach (string n in new[] { "com.twest.ages.anim", "com.twest.ages.vehicles", "com.twest.ages.physics" })
            {
                Assert.AreEqual(UpdateState.Skipped, r.Find(n).State, n);
                Assert.IsNotEmpty(r.Find(n).Note, n);
            }
            StringAssert.Contains("pinned", r.Find("com.twest.ages.physics").Note);
            Assert.AreEqual(UpdateState.Available, r.Find("com.twest.ages").State, "#main follows the branch");
            Assert.AreEqual(1, AgesUpdateChecker.PlanUpdateAll(r).AddNames.Count);
        }

        [Test]
        public void OtherRepositoriesAreNotCompared()
        {
            var p = Git("com.twest.ages", 3);
            p.ManifestValue = "https://github.com/someone/fork.git?path=Packages/com.twest.ages";
            p.RepositoryUrl = p.ManifestValue;
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(p), Remote(10), DateTime.UtcNow);
            Assert.AreEqual(UpdateState.Skipped, r.Find("com.twest.ages").State);
        }

        [Test]
        public void UpdateAllIsOnePlanWithEveryUpdatablePackage()
        {
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(Git("com.twest.ages", 1), Git("com.twest.ages.physics", 2), Git("com.twest.ages.anim", 10)), Remote(10), DateTime.UtcNow);
            var plan = AgesUpdateChecker.PlanUpdateAll(r);
            Assert.IsTrue(plan.Ok && plan.Update);
            CollectionAssert.AreEqual(new[] { "com.twest.ages", "com.twest.ages.physics" }, plan.AddNames);
            Assert.AreEqual(Url + "com.twest.ages", plan.AddIds[0]);
            StringAssert.StartsWith("Updating ", plan.Describe(Catalog()));
        }

        [Test]
        public void UpdateAllRunsAsASingleClientCall()
        {
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(Git("com.twest.ages", 1), Git("com.twest.ages.physics", 2)), Remote(10), DateTime.UtcNow);
            var client = new FakeClient();
            var job = new InstallJob(Catalog(), AgesUpdateChecker.PlanUpdateAll(r), client);
            job.Start();
            while (job.Tick()) { }
            Assert.AreEqual(InstallJob.State.Succeeded, job.Status);
            Assert.AreEqual(1, client.Calls);
            Assert.AreEqual(2, client.Added.Count);
            Assert.AreEqual(0, client.Removed.Count);
        }

        sealed class FakeClient : IPackageClient
        {
            public int Calls; public List<string> Added, Removed;
            sealed class Op : IPackageOperation { public bool IsDone => true; public bool Succeeded => true; public string Error => null; }
            public IPackageOperation AddAndRemove(IReadOnlyList<string> add, IReadOnlyList<string> remove) { Calls++; Added = add.ToList(); Removed = remove.ToList(); return new Op(); }
        }

        [TestCase(RemoteStatus.Offline)]
        [TestCase(RemoteStatus.RateLimited)]
        [TestCase(RemoteStatus.Failed)]
        public void AnUnreachableRemoteGivesAQuietReportWithNoUpdates(RemoteStatus status)
        {
            var info = new RemoteInfo { Status = status, Message = "no" };
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(Git("com.twest.ages", 1)), info, DateTime.UtcNow);
            Assert.IsFalse(r.Reached);
            Assert.AreEqual(0, r.AvailableCount);
            Assert.AreEqual(0, AgesUpdateChecker.PlanUpdateAll(r).AddNames.Count);
        }

        [Test]
        public void ParsesGitHubCommitListsAndKeepsOnlyTheSubject()
        {
            string json = "[{\"sha\":\"" + H(2) + "\",\"commit\":{\"message\":\"Fix water\\n\\nLong body\"},\"parents\":[{\"sha\":\"" + H(1) + "\"}]},"
                        + "{\"sha\":\"" + H(1) + "\",\"commit\":{\"message\":\"Start\"}}]";
            var info = GitHubRemote.ParseCommits(json);
            Assert.AreEqual(RemoteStatus.Ok, info.Status);
            Assert.AreEqual(H(2), info.Head);
            Assert.AreEqual("Fix water", info.Commits[0].Subject);
            Assert.AreEqual("Start", info.Commits[1].Subject);
            Assert.AreEqual(RemoteStatus.Failed, GitHubRemote.ParseCommits("[]").Status);
            Assert.AreEqual(RemoteStatus.Failed, GitHubRemote.ParseCommits("not json").Status);
        }

        [Test]
        public void ScheduleRules()
        {
            var now = new DateTime(2026, 5, 2, 12, 0, 0, DateTimeKind.Utc);
            Assert.IsTrue(AgesUpdateSchedule.CheckDue(UpdateFrequency.OnEditorStart, now, now, false));
            Assert.IsFalse(AgesUpdateSchedule.CheckDue(UpdateFrequency.OnEditorStart, now, now, true), "once per session");
            Assert.IsTrue(AgesUpdateSchedule.CheckDue(UpdateFrequency.Daily, DateTime.MinValue, now, false));
            Assert.IsFalse(AgesUpdateSchedule.CheckDue(UpdateFrequency.Daily, now.AddHours(-3), now, false));
            Assert.IsTrue(AgesUpdateSchedule.CheckDue(UpdateFrequency.Daily, now.AddHours(-25), now, false));
            Assert.IsTrue(AgesUpdateSchedule.SafeToUpdate(false, false, false, false, false));
            Assert.IsFalse(AgesUpdateSchedule.SafeToUpdate(true, false, false, false, false), "Play mode");
            Assert.IsFalse(AgesUpdateSchedule.SafeToUpdate(false, true, false, false, false), "entering Play mode");
            Assert.IsFalse(AgesUpdateSchedule.SafeToUpdate(false, false, true, false, false), "compiling");
            Assert.IsFalse(AgesUpdateSchedule.SafeToUpdate(false, false, false, false, true), "another install");
            Assert.IsTrue(AgesUpdateSchedule.NoticeDue("", now));
            Assert.IsFalse(AgesUpdateSchedule.NoticeDue("2026-05-02", new DateTime(2026, 5, 2, 23, 0, 0)));
        }

        [Test]
        public void SummaryIsOneLine()
        {
            var r = AgesUpdateChecker.Evaluate(Catalog(), Set(Git("com.twest.ages", 8)), Remote(10), DateTime.UtcNow);
            string s = AgesUpdateChecker.Summary(r, Catalog());
            Assert.IsFalse(s.Contains("\n"));
            StringAssert.Contains("2 new commits", s);
            StringAssert.Contains("Change 10", s);
        }

        [Test]
        public void TheDefaultIsOffAndTheViewShowsUpdateAllForAvailableUpdates()
        {
            string key = AgesUpdates.AutoKey;
            bool had = UnityEditor.EditorPrefs.HasKey(key);
            bool old = UnityEditor.EditorPrefs.GetBool(key, false);
            var oldReport = AgesUpdates.Report;
            try
            {
                UnityEditor.EditorPrefs.DeleteKey(key);
                Assert.IsFalse(AgesUpdates.Auto, "automatic update is off by default");
                var r = AgesUpdateChecker.Evaluate(Catalog(), Set(Git("com.twest.ages", 1), Git("com.twest.ages.anim", 2)), Remote(10), DateTime.UtcNow);
                AgesUpdates.SetReport(r);
                InstallPlan got = null;
                var view = new AgesUpdatesView(Catalog(), p => { got = p; return null; }, () => false);
                var all = view.Q<Button>("update-all");
                Assert.AreEqual(DisplayStyle.Flex, all.style.display.value);
                StringAssert.Contains("(2)", all.text);
                Assert.IsNotNull(view.Q("release-notes"));
                Assert.IsFalse(view.Q<Toggle>("auto-update").value);
                view.UpdateAll();
                Assert.IsNotNull(got, "Update all runs the plan");
                Assert.AreEqual(2, got.AddNames.Count);

                AgesUpdates.SetReport(new UpdateReport { Status = RemoteStatus.Offline, Message = "x" });
                view.Refresh();
                Assert.AreEqual(DisplayStyle.None, view.Q<Button>("update-all").style.display.value);
            }
            finally
            {
                if (had) UnityEditor.EditorPrefs.SetBool(key, old); else UnityEditor.EditorPrefs.DeleteKey(key);
                AgesUpdates.SetReport(oldReport);
            }
        }
    }
}
