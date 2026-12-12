// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Playtest
{
    /// <summary>A clip saved on behalf of a report (the Clips bridge provides one when AGES Clips is installed).</summary>
    public interface IPlaytestClipRequest
    {
        bool Done { get; }
        string File { get; }
        string Error { get; }
    }

    public interface IPlaytestClipSource
    {
        /// <summary>One line for the HUD, for example "REC 28 s buffered". Null for none.</summary>
        string Status { get; }
        IPlaytestClipRequest Save(string caption);
    }

    /// <summary>
    /// What a game calls: mark where the tester is, which job they work on and when they fail. All calls do nothing when the kit is not running,
    /// so they can stay in the game for every build.
    /// </summary>
    public static class Playtest
    {
        /// <summary>Gives the clip source used by bug reports. Set by the Clips bridge.</summary>
        public static IPlaytestClipSource ClipSource;

        /// <summary>Where the tester is in the world, for reports and the quit heat map. Without one the subject or the main camera is used.</summary>
        public static Func<Vector3?> PositionProvider;

        /// <summary>Extra lines for every report: the current job, difficulty, a seed. Keep values short and free of personal data.</summary>
        public static Func<IEnumerable<KeyValuePair<string, string>>> ExtraContext;

        /// <summary>True while a kit window (feedback, bug report, survey, consent) is open. A game can pause its own input.</summary>
        public static bool UiOpen => PlaytestKit.Instance != null && PlaytestKit.Instance.UiOpen;

        public static string BuildId => PlaytestBuildInfo.Id;
        public static string SessionId => PlaytestKit.Instance != null ? PlaytestKit.Instance.Telemetry.Data.sessionId : "";
        public static bool Running => PlaytestKit.Instance != null;

        /// <summary>Raised on the main thread after a report folder was written. The second argument is the folder.</summary>
        public static event Action<PlaytestReport, string> ReportSaved;
        internal static void RaiseReportSaved(PlaytestReport r, string dir) => ReportSaved?.Invoke(r, dir);

        public static event Action<Transform> SubjectChanged;

        public static void SetSubject(Transform t)
        {
            if (PlaytestKit.Instance != null) PlaytestKit.Instance.subject = t;
            SubjectChanged?.Invoke(t);
        }

        /// <summary>A named place or moment in the game ("Harbor street, prep phase"). The last one before quitting says where players stop.</summary>
        public static void Checkpoint(string label) => PlaytestKit.Instance?.Telemetry.Checkpoint(label);

        public static void JobStarted(string job) => PlaytestKit.Instance?.Telemetry.JobStarted(job);
        public static void JobEnded(string job, bool success) => PlaytestKit.Instance?.Telemetry.JobEnded(job, success);
        public static void Fail(string job) => JobEnded(job, false);
        public static void Death(string job = null) => PlaytestKit.Instance?.Telemetry.Death(job);
        public static void Event(string name, string detail = null) => PlaytestKit.Instance?.Telemetry.Event(name, detail);

        /// <summary>Saves a bug report now (the same as the bug key).</summary>
        public static void ReportBug(string note = null) => PlaytestKit.Instance?.BeginBugReport(note);

        public static void OpenFeedback() => PlaytestKit.Instance?.OpenFeedback();

        /// <summary>Starts the quit sequence: the survey, then the session summary, then the game closes.</summary>
        public static void EndSession() { if (PlaytestKit.Instance != null) PlaytestKit.Instance.RequestQuit(); else Application.Quit(); }

        /// <summary>Creates the kit if it is not in the scene. Returns the running kit.</summary>
        public static PlaytestKit Ensure() => PlaytestKit.Ensure();
    }
}
