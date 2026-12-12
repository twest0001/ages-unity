// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using UnityEngine;

namespace Ages.Playtest
{
    public sealed partial class PlaytestKit
    {
        /// <summary>
        /// <c>-ages-selftest</c>: the build sends one bug report, one piece of feedback, one survey and a session summary to the configured endpoint, prints
        /// <c>AGES-PASS playtest.selftest</c> or <c>AGES-FAIL playtest.selftest</c> in its log and exits with code 0 or 1. Use it to check an endpoint with a real
        /// build before sending the build to friends. Works without a window (<c>-batchmode -nographics</c>).
        /// </summary>
        static bool SelfTestRequested()
        {
            foreach (var a in Environment.GetCommandLineArgs()) if (a == "-ages-selftest") return true;
            return false;
        }

        IEnumerator SelfTest()
        {
            yield return new WaitForSecondsRealtime(1.5f);
            Debug.Log("[ages:playtest] self test: uploads " + (Config.HasEndpoint ? "on" : "off") + ", build " + PlaytestBuildInfo.Id);
            SetConsent(true);
            Telemetry.Checkpoint("Self test checkpoint");
            Telemetry.JobStarted("Self test job"); Telemetry.Death(); Telemetry.JobEnded("Self test job", false);
            int sent = 0, failed = 0;
            string lastError = "";
            Action<UploadResult> count = r => { if (!Config.HasEndpoint) return; if (r.ok) sent++; else { failed++; lastError = r.message; } };

            // bug report
            yield return BugRoutine("self test bug report");
            while (_bugClip != null && !_bugClip.Done) yield return null;
            PollBugClip();
            _bugReport.text = "self test bug report";
            ReportFolder.Write(_bugDir, _bugReport);
            string bugDir = _bugDir;
            CloseUi();
            bool done = false;
            QueueUpload(bugDir, r => { count(r); done = true; });
            while (!done) yield return null;

            // feedback
            yield return FeedbackRoutine();
            _text = "self test feedback"; _category = 1;
            string feedbackDir = null;
            Playtest.ReportSaved += OnSaved;
            void OnSaved(PlaytestReport r, string dir) { if (r.kind == "feedback") feedbackDir = dir; }
            SendFeedback();
            Playtest.ReportSaved -= OnSaved;
            if (feedbackDir != null && Config.HasEndpoint)
            {
                float limit = Time.realtimeSinceStartup + 20f;
                while (!ReportFolder.IsSent(feedbackDir) && Time.realtimeSinceStartup < limit) yield return null; // SendFeedback uploads by itself
                if (ReportFolder.IsSent(feedbackDir)) sent++; else { failed++; lastError = "the feedback was not sent"; }
            }

            // survey and session summary go through the same code as a normal quit
            _surveyAsked = true;
            string surveyDir = null;
            Playtest.ReportSaved += OnSurvey;
            void OnSurvey(PlaytestReport r, string dir) { if (r.kind == "survey") surveyDir = dir; }
            _fun = 4; _confusing = "self test"; _laugh = "self test";
            CloseUi();
            OpenState(UiState.Survey);
            SendSurvey();
            Playtest.ReportSaved -= OnSurvey;
            while (_state != UiState.None) yield return null;
            if (surveyDir != null) { if (ReportFolder.IsSent(surveyDir)) sent++; else if (Config.HasEndpoint) { failed++; lastError = "the survey was not sent"; } }

            Telemetry.Write(Frames, true);
            if (Config.HasEndpoint)
            {
                string dir = ReportFolder.Create("session", PlaytestBuildInfo.Id);
                var rep = NewReport("session");
                System.IO.File.WriteAllText(System.IO.Path.Combine(dir, "telemetry.json"), Telemetry.ToJsonNow(Frames, true));
                rep.files.Add("telemetry.json");
                ReportFolder.Write(dir, rep);
                done = false;
                yield return ReportUploader.Send(dir, Config, r => { count(r); done = true; });
                while (!done) yield return null;
            }

            bool ok = failed == 0 && (sent >= 4 || !Config.HasEndpoint);
            Debug.Log((ok ? "AGES-PASS" : "AGES-FAIL") + " playtest.selftest sent=" + sent + " failed=" + failed + (lastError.Length > 0 ? " last=" + lastError : "") + " endpoint=" + (Config.HasEndpoint ? "yes" : "no"));
            _quitAllowed = true;
            Application.Quit(ok ? 0 : 1);
        }
    }
}
