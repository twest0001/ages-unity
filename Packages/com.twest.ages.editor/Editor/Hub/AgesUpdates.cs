// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using System.Threading.Tasks;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// Keeps the Hub's view of GitHub updates: the last report, the per-user settings
    /// (EditorPrefs, automatic update off by default), the check on editor start, and the automatic update.
    /// </summary>
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesUpdates
    {
        public const string AutoKey = "Ages.Update.Auto", FrequencyKey = "Ages.Update.Frequency", LastCheckKey = "Ages.Update.LastCheckTicks", NoticeKey = "Ages.Update.NoticeDay";
        const string ReportKey = "Ages.Update.Report", SessionCheckedKey = "Ages.Update.CheckedThisSession";

        public static IAgesRemote Remote = new GitHubRemote();
        public static event Action Changed;
        public static bool Checking { get; private set; }
        static UpdateReport s_Report;
        static bool s_AutoPending;

        // -agesAutoUpdate in batch mode: run the start-up path with automatic update on, without touching the user's preferences.
        static readonly bool s_BatchAuto = Application.isBatchMode && Array.IndexOf(Environment.GetCommandLineArgs(), "-agesAutoUpdate") >= 0;

        public static bool Auto
        {
            get => s_BatchAuto || EditorPrefs.GetBool(AutoKey, false);
            set { EditorPrefs.SetBool(AutoKey, value); Changed?.Invoke(); if (value) ScheduleStartup(); }
        }

        public static UpdateFrequency Frequency
        {
            get => EditorPrefs.GetInt(FrequencyKey, 0) == 1 ? UpdateFrequency.Daily : UpdateFrequency.OnEditorStart;
            set { EditorPrefs.SetInt(FrequencyKey, (int)value); Changed?.Invoke(); }
        }

        static DateTime LastCheckUtc
        {
            get { long t = long.Parse(EditorPrefs.GetString(LastCheckKey, "0")); return t > 0 ? new DateTime(t, DateTimeKind.Utc) : DateTime.MinValue; }
            set => EditorPrefs.SetString(LastCheckKey, value.Ticks.ToString());
        }

        public static UpdateReport Report
        {
            get
            {
                if (s_Report == null)
                {
                    string json = SessionState.GetString(ReportKey, "");
                    if (json.Length > 0) { try { s_Report = JsonUtility.FromJson<UpdateReport>(json); } catch (Exception) { } }
                }
                return s_Report;
            }
        }

        /// <summary>For tests: replaces the report without a check.</summary>
        public static void SetReport(UpdateReport r)
        {
            s_Report = r;
            SessionState.SetString(ReportKey, r == null ? "" : JsonUtility.ToJson(r));
            Changed?.Invoke();
        }

        static AgesUpdates()
        {
            if (Application.isBatchMode && !s_BatchAuto) return;
            ScheduleStartup();
        }

        static void ScheduleStartup()
        {
            if (Application.isBatchMode && !s_BatchAuto) return;
            EditorApplication.delayCall += () =>
            {
                bool done = SessionState.GetBool(SessionCheckedKey, false);
                if (!s_BatchAuto && !AgesUpdateSchedule.CheckDue(Frequency, LastCheckUtc, DateTime.UtcNow, done)) return;
                s_AutoPending = true;
                EditorApplication.update -= WaitForCalmEditor;
                EditorApplication.update += WaitForCalmEditor;
            };
        }

        static bool Safe() => AgesUpdateSchedule.SafeToUpdate(EditorApplication.isPlayingOrWillChangePlaymode, EditorApplication.isPlaying != EditorApplication.isPlayingOrWillChangePlaymode,
            EditorApplication.isCompiling, EditorApplication.isUpdating, AgesInstallRunner.Busy);

        static void WaitForCalmEditor()
        {
            if (!s_AutoPending) { EditorApplication.update -= WaitForCalmEditor; return; }
            if (!Safe()) return;
            EditorApplication.update -= WaitForCalmEditor;
            s_AutoPending = false;
            SessionState.SetBool(SessionCheckedKey, true);
            _ = CheckAsync(manual: false);
        }

        /// <summary>The Hub's "Check for updates" button.</summary>
        public static Task<UpdateReport> CheckNow() => CheckAsync(manual: true);

        static async Task<UpdateReport> CheckAsync(bool manual)
        {
            if (Checking) return Report;
            Checking = true;
            Changed?.Invoke();
            UpdateReport report;
            try
            {
                var remote = await Remote.FetchAsync();
                report = AgesUpdateChecker.Evaluate(AgesCatalog.LoadShipped(), AgesInstaller.ReadInstalled(), remote, DateTime.UtcNow);
            }
            catch (Exception e)
            {
                report = new UpdateReport { Status = RemoteStatus.Failed, Message = e.Message, CheckedAtTicksUtc = DateTime.UtcNow.Ticks };
            }
            Checking = false;
            if (report.Reached) LastCheckUtc = DateTime.UtcNow;
            SetReport(report);
            if (!manual) AfterBackgroundCheck(report);
            return report;
        }

        static void ExitWhenDone()
        {
            if (AgesInstallRunner.Busy) return;
            AgesInstallRunner.Changed -= ExitWhenDone;
            bool ok = AgesInstallRunner.Current?.Status == InstallJob.State.Succeeded;
            Debug.Log(ok ? "AGES-PASS hub.autoUpdate" : "AGES-FAIL hub.autoUpdate");
            EditorApplication.Exit(ok ? 0 : 1);
        }

        static void AfterBackgroundCheck(UpdateReport report)
        {
            if (!report.Reached || report.AvailableCount == 0)
            {
                if (s_BatchAuto) { Debug.Log("AGES-HUB auto update: nothing to update (" + report.Status + ")"); EditorApplication.Exit(report.Reached ? 0 : 1); }
                return;
            }
            var catalog = AgesCatalog.LoadShipped();
            if (Auto)
            {
                if (!Safe()) return;   // a later start or a Hub click does it; never in the middle of play mode or a compile
                var plan = AgesUpdateChecker.PlanUpdateAll(report);
                Debug.Log("[AGES] Updating " + AgesUpdateChecker.Summary(report, catalog));
                AgesInstallRunner.Start(catalog, plan);
                if (s_BatchAuto) AgesInstallRunner.Changed += ExitWhenDone;
                return;
            }
            if (AgesUpdateSchedule.NoticeDue(EditorPrefs.GetString(NoticeKey, ""), DateTime.Now))
            {
                EditorPrefs.SetString(NoticeKey, DateTime.Now.ToString("yyyy-MM-dd"));
                Debug.Log("[AGES] Updates available: " + AgesUpdateChecker.Summary(report, catalog) + " Open Window > AGES > Hub and press Update all, or turn on Automatically update AGES.");
            }
        }
    }
}
