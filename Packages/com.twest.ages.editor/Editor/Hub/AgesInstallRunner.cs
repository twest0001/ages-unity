// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Threading;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// Runs one install job at a time for the Hub's buttons: shows it in Unity's background
    /// task list (Progress API), polls it from the editor loop, and remembers the outcome across
    /// the domain reload that a successful install triggers.
    /// </summary>
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesInstallRunner
    {
        const string ProgressKey = "Ages.Hub.ProgressId";
        const string ResultKey = "Ages.Hub.LastResult";

        public static InstallJob Current { get; private set; }
        public static event Action Changed;
        static int s_Progress = -1;
        public static Func<IPackageClient> ClientFactory = () => new UpmPackageClient();

        static AgesInstallRunner()
        {
            // A successful add or remove reloads the domain before the job can finish its progress item.
            int stale = SessionState.GetInt(ProgressKey, -1);
            if (stale >= 0)
            {
                SessionState.EraseInt(ProgressKey);
                if (Progress.Exists(stale)) Progress.Finish(stale, Progress.Status.Succeeded);
            }
        }

        /// <summary>The message left by the last finished install (shown once in the Hub).</summary>
        public static string TakeLastResult()
        {
            string r = SessionState.GetString(ResultKey, "");
            SessionState.EraseString(ResultKey);
            return r;
        }

        public static bool Busy => Current != null && Current.Status == InstallJob.State.Running;

        /// <summary>Starts the plan; returns null when another job is still running.</summary>
        public static InstallJob Start(AgesCatalog catalog, InstallPlan plan)
        {
            if (Busy) return null;
            if (plan.Ok && plan.AddIds.Exists(id => id.Contains("://")) && Application.internetReachability == NetworkReachability.NotReachable)
                plan.Error = "No network connection, so the package cannot be downloaded from git. Connect to the internet and try again.";
            var job = new InstallJob(catalog, plan, ClientFactory());
            Current = job;
            job.Start(EditorApplication.timeSinceStartup);
            if (job.Status == InstallJob.State.Running)
            {
                s_Progress = Progress.Start("AGES systems", job.Description, Progress.Options.Indefinite);
                SessionState.SetInt(ProgressKey, s_Progress);
                SessionState.SetString(ResultKey, "Done: " + job.Description.Replace("Installing", "installed").Replace("Updating", "updated").Replace("Removing", "removed") + ".");
                EditorApplication.update -= Poll;
                EditorApplication.update += Poll;
            }
            else Finished(job);
            Changed?.Invoke();
            return job;
        }

        static void Poll()
        {
            if (Current == null) { EditorApplication.update -= Poll; return; }
            if (Current.Tick())
            {
                if (Progress.Exists(s_Progress)) Progress.SetDescription(s_Progress, $"{Current.Description} ({EditorApplication.timeSinceStartup - Current.StartedAt:0} s)");
                return;
            }
            EditorApplication.update -= Poll;
            Finished(Current);
            Changed?.Invoke();
        }

        static void Finished(InstallJob job)
        {
            if (s_Progress >= 0 && Progress.Exists(s_Progress))
                Progress.Finish(s_Progress, job.Status == InstallJob.State.Succeeded ? Progress.Status.Succeeded : Progress.Status.Failed);
            s_Progress = -1;
            SessionState.EraseInt(ProgressKey);
            if (job.Status == InstallJob.State.Failed)
            {
                SessionState.EraseString(ResultKey);
                Debug.LogError("[AGES Hub] " + job.Error + (string.IsNullOrEmpty(job.RawError) ? "" : "\n" + job.RawError));
            }
        }

        public static void Dismiss() { if (!Busy) { Current = null; Changed?.Invoke(); } }

        /// <summary>Runs the plan to the end on the calling thread (batch mode and tests); the same job and client the button uses.</summary>
        public static InstallJob RunBlocking(AgesCatalog catalog, InstallPlan plan, IPackageClient client = null, int timeoutSeconds = 1800)
        {
            var job = new InstallJob(catalog, plan, client ?? ClientFactory());
            job.Start(EditorApplication.timeSinceStartup);
            var end = DateTime.UtcNow.AddSeconds(timeoutSeconds);
            while (job.Tick())
            {
                if (DateTime.UtcNow > end) throw new TimeoutException("Package Manager did not finish in " + timeoutSeconds + " s.");
                Thread.Sleep(50);
            }
            return job;
        }
    }
}
