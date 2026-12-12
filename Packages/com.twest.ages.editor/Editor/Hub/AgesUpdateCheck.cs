// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading.Tasks;
using UnityEngine;

namespace Ages.EditorKit
{
    public enum RemoteStatus { Ok, Offline, RateLimited, Failed }

    /// <summary>One commit on the remote main branch: full hash and first line of the message.</summary>
    [Serializable]
    public struct RemoteCommit { public string Sha, Subject; }

    /// <summary>What the remote said: the newest commits of main, newest first.</summary>
    public sealed class RemoteInfo
    {
        public RemoteStatus Status = RemoteStatus.Ok;
        public string Message = "";
        public List<RemoteCommit> Commits = new List<RemoteCommit>();
        public string Head => Commits.Count > 0 ? Commits[0].Sha : null;
    }

    /// <summary>Where the latest commits come from. Tests use a fake; the Hub uses <see cref="GitHubRemote"/>.</summary>
    public interface IAgesRemote
    {
        Task<RemoteInfo> FetchAsync();
    }

    /// <summary>The public GitHub API: no token, one small request, failures reported as a status instead of thrown.</summary>
    public sealed class GitHubRemote : IAgesRemote
    {
        public const string Repository = "twest0001/ages-unity";
        public const int Count = 100;
        static HttpClient s_Client;

        [Serializable] sealed class Inner { public string message; }
        [Serializable] sealed class Item { public string sha; public Inner commit; }
        [Serializable] sealed class Items { public Item[] items; }

        public async Task<RemoteInfo> FetchAsync()
        {
            var info = new RemoteInfo();
            try
            {
                if (s_Client == null)
                {
                    s_Client = new HttpClient { Timeout = TimeSpan.FromSeconds(10) };
                    s_Client.DefaultRequestHeaders.UserAgent.ParseAdd("ages-hub");
                    s_Client.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
                }
                using (var r = await s_Client.GetAsync($"https://api.github.com/repos/{Repository}/commits?sha=main&per_page={Count}"))
                {
                    if (r.StatusCode == HttpStatusCode.Forbidden || (int)r.StatusCode == 429)
                    {
                        info.Status = RemoteStatus.RateLimited;
                        info.Message = "GitHub is limiting requests from this address. The check will work again later.";
                        return info;
                    }
                    if (!r.IsSuccessStatusCode)
                    {
                        info.Status = RemoteStatus.Failed;
                        info.Message = "GitHub answered " + (int)r.StatusCode + ".";
                        return info;
                    }
                    string body = await r.Content.ReadAsStringAsync();
                    return ParseCommits(body);   // resumes on the editor thread, where JsonUtility is allowed
                }
            }
            catch (Exception e) when (e is HttpRequestException || e is TaskCanceledException || e is System.IO.IOException || e is WebException)
            {
                info.Status = RemoteStatus.Offline;
                info.Message = "GitHub could not be reached.";
                return info;
            }
            catch (Exception e)
            {
                info.Status = RemoteStatus.Failed;
                info.Message = e.Message;
                return info;
            }
        }

        /// <summary>Reads the JSON array GitHub returns for a commit list.</summary>
        public static RemoteInfo ParseCommits(string json)
        {
            var info = new RemoteInfo();
            Items doc = null;
            try { doc = JsonUtility.FromJson<Items>("{\"items\":" + json + "}"); } catch (ArgumentException) { }
            if (doc?.items == null || doc.items.Length == 0 || string.IsNullOrEmpty(doc.items[0].sha))
            {
                info.Status = RemoteStatus.Failed;
                info.Message = "GitHub's answer could not be read.";
                return info;
            }
            foreach (var i in doc.items)
            {
                string m = i.commit?.message ?? "";
                int nl = m.IndexOf('\n');
                info.Commits.Add(new RemoteCommit { Sha = i.sha, Subject = (nl >= 0 ? m.Substring(0, nl) : m).Trim() });
            }
            return info;
        }
    }

    public enum UpdateState { UpToDate, Available, Skipped }

    [Serializable]
    public sealed class PackageUpdate
    {
        public string Name, LockedHash, Note;
        public UpdateState State;
        /// <summary>The manifest value to add again so the Package Manager re-resolves it (git packages only).</summary>
        public string Identifier;
    }

    /// <summary>The outcome of one "Check for updates".</summary>
    [Serializable]
    public sealed class UpdateReport
    {
        public RemoteStatus Status;
        public string Message = "";
        public string Head = "";
        /// <summary>Subjects of the commits between the oldest locked hash and the head, newest first.</summary>
        public List<string> Notes = new List<string>();
        /// <summary>The oldest locked hash was not among the newest commits, so Notes is only the newest part.</summary>
        public bool NotesTruncated;
        public List<PackageUpdate> Packages = new List<PackageUpdate>();
        public long CheckedAtTicksUtc;

        public IEnumerable<PackageUpdate> Available => Packages.Where(p => p.State == UpdateState.Available);
        public int AvailableCount => Available.Count();
        public PackageUpdate Find(string name) => Packages.FirstOrDefault(p => p.Name == name);
        public bool Reached => Status == RemoteStatus.Ok;
        public static string Short(string hash) => string.IsNullOrEmpty(hash) ? "" : hash.Substring(0, Math.Min(7, hash.Length));
    }

    /// <summary>How often the Hub looks for new commits on its own.</summary>
    public enum UpdateFrequency { OnEditorStart = 0, Daily = 1 }

    /// <summary>Compares the installed git hashes with the remote and plans the update. No Unity API is touched, so the fake-remote tests cover all of it.</summary>
    public static class AgesUpdateChecker
    {
        public static bool IsAgesRepository(string manifestValue) =>
            manifestValue != null && manifestValue.IndexOf("github.com/" + GitHubRemote.Repository, StringComparison.OrdinalIgnoreCase) >= 0;

        /// <summary>The #ref part of a manifest git value, or "".</summary>
        public static string RefOf(string manifestValue)
        {
            int h = (manifestValue ?? "").LastIndexOf('#');
            return h >= 0 ? manifestValue.Substring(h + 1) : "";
        }

        public static UpdateReport Evaluate(AgesCatalog catalog, IReadOnlyDictionary<string, InstalledPackage> installed, RemoteInfo remote, DateTime nowUtc)
        {
            var report = new UpdateReport { Status = remote.Status, Message = remote.Message, Head = remote.Head ?? "", CheckedAtTicksUtc = nowUtc.Ticks };
            if (remote.Status != RemoteStatus.Ok) return report;

            int oldest = -1;           // index of the oldest locked commit that is in the list; -2 when one is not
            foreach (var p in installed.Values.OrderBy(p => p.Name, StringComparer.Ordinal))
            {
                if (catalog.Find(p.Name) == null) continue;
                var u = new PackageUpdate { Name = p.Name, LockedHash = p.GitHash ?? "" };
                report.Packages.Add(u);
                switch (p.Source)
                {
                    case PackageSourceKind.Local: u.State = UpdateState.Skipped; u.Note = "installed from a local folder; update that folder yourself"; continue;
                    case PackageSourceKind.Embedded: u.State = UpdateState.Skipped; u.Note = "embedded in this project's Packages folder; not touched"; continue;
                    case PackageSourceKind.Registry: u.State = UpdateState.Skipped; u.Note = "installed from a registry"; continue;
                    case PackageSourceKind.Git: break;
                    default: u.State = UpdateState.Skipped; u.Note = "installed in a way the Hub does not update"; continue;
                }
                string value = p.ManifestValue ?? "";
                if (!IsAgesRepository(value) && !IsAgesRepository(p.RepositoryUrl)) { u.State = UpdateState.Skipped; u.Note = "comes from another repository"; continue; }
                string r = RefOf(value);
                if (r.Length > 0 && r != "main" && r != "master") { u.State = UpdateState.Skipped; u.Note = $"pinned to {r} in the manifest; change the #ref to follow main"; continue; }
                if (string.IsNullOrEmpty(u.LockedHash)) { u.State = UpdateState.Skipped; u.Note = "its locked commit is unknown"; continue; }
                u.Identifier = value.Length > 0 && value.Contains("://") ? value : null;
                if (u.Identifier == null) { u.State = UpdateState.Skipped; u.Note = "its git address is not in the manifest"; continue; }

                if (remote.Head.StartsWith(u.LockedHash, StringComparison.OrdinalIgnoreCase) || u.LockedHash.StartsWith(remote.Head, StringComparison.OrdinalIgnoreCase))
                { u.State = UpdateState.UpToDate; continue; }
                u.State = UpdateState.Available;
                int idx = remote.Commits.FindIndex(c => c.Sha.StartsWith(u.LockedHash, StringComparison.OrdinalIgnoreCase));
                if (idx < 0) oldest = -2;
                else if (oldest != -2) oldest = Math.Max(oldest, idx);
            }

            if (report.AvailableCount > 0)
            {
                int take = oldest >= 0 ? oldest : Math.Min(remote.Commits.Count, 15);
                report.NotesTruncated = oldest < 0;
                for (int i = 0; i < take && i < remote.Commits.Count; i++) report.Notes.Add(remote.Commits[i].Subject);
            }
            return report;
        }

        /// <summary>One plan that adds every updatable package again, so the Package Manager resolves them together.</summary>
        public static InstallPlan PlanUpdateAll(UpdateReport report)
        {
            var plan = new InstallPlan { Update = true };
            foreach (var u in report.Available)
            {
                plan.AddNames.Add(u.Name);
                plan.AddIds.Add(u.Identifier);
            }
            return plan;
        }

        /// <summary>One line for the console.</summary>
        public static string Summary(UpdateReport r, AgesCatalog catalog)
        {
            var names = r.Available.Select(u => catalog?.Find(u.Name)?.displayName ?? u.Name).ToList();
            string head = UpdateReport.Short(r.Head);
            string first = r.Notes.Count > 0 ? $" Newest change: \"{r.Notes[0]}\"." : "";
            return $"{names.Count} package{(names.Count == 1 ? "" : "s")} ({string.Join(", ", names)}) to {head}, {r.Notes.Count}{(r.NotesTruncated ? "+" : "")} new commit{(r.Notes.Count == 1 ? "" : "s")}.{first}";
        }
    }

    /// <summary>When the automatic check and update may run. Pure, so the timing rules are tested.</summary>
    public static class AgesUpdateSchedule
    {
        public static bool CheckDue(UpdateFrequency f, DateTime lastCheckUtc, DateTime nowUtc, bool alreadyCheckedThisSession)
        {
            if (alreadyCheckedThisSession) return false;
            if (f == UpdateFrequency.OnEditorStart) return true;
            return lastCheckUtc == DateTime.MinValue || nowUtc - lastCheckUtc >= TimeSpan.FromHours(24) || lastCheckUtc > nowUtc;
        }

        public static bool SafeToUpdate(bool playing, bool changingPlayMode, bool compiling, bool updatingAssets, bool installBusy) =>
            !playing && !changingPlayMode && !compiling && !updatingAssets && !installBusy;

        /// <summary>The "updates available" console line is written once per calendar day.</summary>
        public static bool NoticeDue(string lastNoticeDay, DateTime nowLocal) => lastNoticeDay != nowLocal.ToString("yyyy-MM-dd");
    }
}
