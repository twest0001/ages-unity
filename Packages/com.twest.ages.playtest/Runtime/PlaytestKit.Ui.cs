// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.IO;
using System.Linq;
using System.Text;
using UnityEngine;

namespace Ages.Playtest
{
    public sealed partial class PlaytestKit
    {
        enum UiState { None, Consent, Feedback, Bug, Survey, Sending }

        static readonly string[] s_categories = { "Bug", "Idea", "Praise", "Other" };

        UiState _state;
        string _text = "", _confusing = "", _laugh = "";
        int _fun, _category;
        bool _includeShot = true;
        byte[] _feedbackShot;
        string _bugDir, _toast, _sendingMessage = "Sending...";
        PlaytestReport _bugReport;
        IPlaytestClipRequest _bugClip;
        bool _bugClipCopied;
        float _bugClipSince;
        float _toastUntil;
        float _prevTimeScale = 1f;
        CursorLockMode _prevLock;
        bool _prevVisible;
        bool _surveyAsked;
        Vector2 _scroll;
        Texture2D _white;

        void OpenState(UiState s)
        {
            if (_state == UiState.None)
            {
                _prevLock = Cursor.lockState; _prevVisible = Cursor.visible;
                Cursor.lockState = CursorLockMode.None; Cursor.visible = true;
                if (pauseWhileOpen) { _prevTimeScale = Time.timeScale; Time.timeScale = 0f; }
            }
            _state = s;
        }

        void CloseUi()
        {
            if (_state == UiState.None) return;
            _state = UiState.None;
            Cursor.lockState = _prevLock; Cursor.visible = _prevVisible;
            if (pauseWhileOpen) Time.timeScale = _prevTimeScale;
        }

        void Toast(string message, float seconds = 5f) { _toast = message; _toastUntil = Time.unscaledTime + seconds; }

        // ---- bug report ----

        /// <summary>Saves everything a bug report holds into a new folder and opens the window where the tester can add a note and send it.</summary>
        public void BeginBugReport(string note)
        {
            if (_state != UiState.None && _state != UiState.Feedback) return;
            StartCoroutine(BugRoutine(note));
        }

        IEnumerator BugRoutine(string note)
        {
            byte[] png = null;
            yield return Screenshot(b => png = b);
            string dir = ReportFolder.Create("bug", PlaytestBuildInfo.Id);
            var r = NewReport("bug");
            r.text = note ?? "";
            if (png != null) { File.WriteAllBytes(Path.Combine(dir, "screenshot.png"), png); r.files.Add("screenshot.png"); }
            File.WriteAllText(Path.Combine(dir, "log.txt"), LogTail.Text(), new UTF8Encoding(false)); r.files.Add("log.txt");
            if (Telemetry.Enabled) { File.WriteAllText(Path.Combine(dir, "telemetry.json"), Telemetry.ToJsonNow(Frames), new UTF8Encoding(false)); r.files.Add("telemetry.json"); }
            Telemetry.Data.bugReports++;
            _bugClip = null; _bugClipCopied = false; _bugClipSince = Time.unscaledTime;
            if (Playtest.ClipSource != null)
            {
                try { _bugClip = Playtest.ClipSource.Save("Bug report"); }
                catch (Exception e) { r.notes.Add("clip failed: " + e.Message); }
            }
            else r.notes.Add("no clip recorder in this build");
            _bugDir = dir; _bugReport = r;
            ReportFolder.Write(dir, r);
            Playtest.RaiseReportSaved(r, dir);
            _text = note ?? "";
            OpenState(UiState.Bug);
        }

        void PollBugClip()
        {
            if (_bugClip == null || _bugClipCopied || !_bugClip.Done) return;
            _bugClipCopied = true;
            try
            {
                if (!string.IsNullOrEmpty(_bugClip.File) && File.Exists(_bugClip.File))
                {
                    string name = "clip" + Path.GetExtension(_bugClip.File);
                    File.Copy(_bugClip.File, Path.Combine(_bugDir, name), true);
                    _bugReport.files.Add(name);
                }
                else _bugReport.notes.Add("clip not saved: " + _bugClip.Error);
            }
            catch (Exception e) { _bugReport.notes.Add("clip not copied: " + e.Message); }
            ReportFolder.Write(_bugDir, _bugReport);
        }

        // ---- feedback ----

        public void OpenFeedback()
        {
            if (_state != UiState.None) return;
            StartCoroutine(FeedbackRoutine());
        }

        IEnumerator FeedbackRoutine()
        {
            _feedbackShot = null;
            yield return Screenshot(b => _feedbackShot = b);
            _text = ""; _category = 0; _includeShot = _feedbackShot != null;
            OpenState(UiState.Feedback);
        }

        void SendFeedback()
        {
            string dir = ReportFolder.Create("feedback", PlaytestBuildInfo.Id);
            var r = NewReport("feedback");
            r.category = s_categories[_category].ToLowerInvariant();
            r.text = Redactor.Scrub(_text);
            if (_includeShot && _feedbackShot != null) { File.WriteAllBytes(Path.Combine(dir, "screenshot.png"), _feedbackShot); r.files.Add("screenshot.png"); }
            Telemetry.Data.feedbacks++;
            ReportFolder.Write(dir, r);
            Playtest.RaiseReportSaved(r, dir);
            CloseUi();
            Toast(Config.HasEndpoint ? "Thanks! Sending your feedback..." : "Thanks! Saved on this PC (no upload address is set).");
            QueueUpload(dir, res => Toast(res.ok ? "Feedback sent. Thank you!" : "Could not send it yet: " + res.message + " It will be retried next time."));
            _feedbackShot = null;
        }

        // ---- quit and survey ----

        bool OnWantsToQuit()
        {
            if (_quitAllowed) return true;
            if (Application.isEditor && !surveyInEditor) return true;
            if (!_quitting) RequestQuit();
            return false;
        }

        public void RequestQuit()
        {
            if (_quitting) return;
            _quitting = true;
            StartCoroutine(QuitRoutine());
        }

        bool ShouldAskSurvey() =>
            Config.surveyOnQuit && !_surveyAsked && PlaytestInstance.Index == 1 && Time.realtimeSinceStartup >= Config.surveyMinSeconds;

        IEnumerator QuitRoutine()
        {
            if (ShouldAskSurvey())
            {
                _surveyAsked = true;
                _fun = 0; _confusing = ""; _laugh = "";
                CloseUi();
                OpenState(UiState.Survey);
                while (_state == UiState.Survey) yield return null;
            }
            try { Telemetry.Write(Frames, true); } catch (Exception) { }
            if (Telemetry.Enabled && Config.HasEndpoint)
            {
                string dir = ReportFolder.Create("session", PlaytestBuildInfo.Id);
                var r = NewReport("session");
                File.WriteAllText(Path.Combine(dir, "telemetry.json"), Telemetry.ToJsonNow(Frames, true), new UTF8Encoding(false));
                r.files.Add("telemetry.json");
                ReportFolder.Write(dir, r);
                _sendingMessage = "Sending the session summary...";
                OpenState(UiState.Sending);
                bool done = false;
                float limit = Time.realtimeSinceStartup + 8f;
                yield return ReportUploader.Send(dir, Config, _ => done = true);
                while (!done && Time.realtimeSinceStartup < limit) yield return null;
            }
            CloseUi();
            _quitAllowed = true;
#if UNITY_EDITOR
            UnityEditor.EditorApplication.isPlaying = false;
#else
            Application.Quit();
#endif
        }

        void SendSurvey()
        {
            string dir = ReportFolder.Create("survey", PlaytestBuildInfo.Id);
            var r = NewReport("survey");
            r.surveyFun = _fun;
            r.surveyConfusing = Redactor.Scrub(_confusing);
            r.surveyLaugh = Redactor.Scrub(_laugh);
            Telemetry.Data.surveyFun = _fun;
            ReportFolder.Write(dir, r);
            Playtest.RaiseReportSaved(r, dir);
            _sendingMessage = "Sending your answers...";
            _state = UiState.Sending;
            StartCoroutine(SendSurveyRoutine(dir));
        }

        IEnumerator SendSurveyRoutine(string dir)
        {
            if (Config.HasEndpoint)
            {
                bool done = false;
                float limit = Time.realtimeSinceStartup + 8f;
                yield return ReportUploader.Send(dir, Config, _ => done = true);
                while (!done && Time.realtimeSinceStartup < limit) yield return null;
            }
            CloseUi();
        }

        // ---- drawing ----

        Texture2D White => _white != null ? _white : (_white = Texture2D.whiteTexture);

        void OnGUI()
        {
            float scale = Mathf.Clamp(Screen.height / 720f, 1f, 2.5f);
            var old = GUI.matrix;
            GUI.matrix = Matrix4x4.TRS(Vector3.zero, Quaternion.identity, Vector3.one * scale);
            float vw = Screen.width / scale, vh = Screen.height / scale;
            try
            {
                if (HudVisible) DrawHud();
                if (_state == UiState.None) DrawCornerButton(vw);
                if (_toast != null && Time.unscaledTime < _toastUntil)
                {
                    var c = new GUIContent(_toast);
                    var size = GUI.skin.box.CalcSize(c);
                    GUI.Box(new Rect(vw - size.x - 24, vh - size.y - 22, size.x + 14, size.y + 8), c);
                }
                switch (_state)
                {
                    case UiState.Consent: Window(vw, vh, 460, 250, "Help improve this playtest?", DrawConsent); break;
                    case UiState.Feedback: Window(vw, vh, 480, 330, "Send feedback", DrawFeedback); break;
                    case UiState.Bug: PollBugClip(); Window(vw, vh, 500, 360, "Bug report saved", DrawBug); break;
                    case UiState.Survey: Window(vw, vh, 520, 400, "Before you go: 3 quick questions", DrawSurvey); break;
                    case UiState.Sending: Window(vw, vh, 360, 90, "Please wait", () => GUILayout.Label(_sendingMessage)); break;
                }
            }
            finally { GUI.matrix = old; }
        }

        void Window(float vw, float vh, float w, float h, string title, Action body)
        {
            // dim the game behind the window
            var prev = GUI.color;
            GUI.color = new Color(0, 0, 0, 0.45f);
            GUI.DrawTexture(new Rect(0, 0, vw, vh), White);
            GUI.color = prev;
            h = Mathf.Min(h, vh - 20); w = Mathf.Min(w, vw - 20);
            var rect = new Rect((vw - w) / 2f, (vh - h) / 2f, w, h);
            GUI.Box(rect, GUIContent.none);
            GUI.Box(rect, GUIContent.none);
            GUILayout.BeginArea(new Rect(rect.x + 14, rect.y + 10, rect.width - 28, rect.height - 20));
            GUILayout.Label("<b>" + title + "</b>", RichLabel());
            GUILayout.Space(6);
            body();
            GUILayout.EndArea();
        }

        static GUIStyle s_rich;
        static GUIStyle RichLabel() => s_rich ?? (s_rich = new GUIStyle(GUI.skin.label) { richText = true, wordWrap = true, fontSize = 16 });
        static GUIStyle s_wrap;
        static GUIStyle Wrapped() => s_wrap ?? (s_wrap = new GUIStyle(GUI.skin.label) { wordWrap = true });

        void DrawCornerButton(float vw)
        {
            if (!Config.showFeedbackButton) return;
            if (GUI.Button(new Rect(vw - 92, 6, 86, 24), "Feedback (" + feedbackKey + ")")) OpenFeedback();
        }

        void DrawConsent()
        {
            GUILayout.Label("May this playtest note how long you play, where you stop, which jobs you fail and how fast the game runs? " +
                            "It is only numbers, with no name, no account and nothing from your PC, and it is written to a file you can read:\n" + PlaytestPaths.Telemetry, Wrapped());
            GUILayout.FlexibleSpace();
            GUILayout.BeginHorizontal();
            if (GUILayout.Button("Yes, share session numbers", GUILayout.Height(30))) { SetConsent(true); CloseUi(); }
            if (GUILayout.Button("No thanks", GUILayout.Height(30))) { SetConsent(false); CloseUi(); }
            GUILayout.EndHorizontal();
            GUILayout.Label("Bug reports and feedback are only sent when you press Send. You can change this in the playtest folder: delete the file ages-playtest.json next to the game to turn the kit off.", Wrapped());
        }

        void DrawFeedback()
        {
            _category = GUILayout.Toolbar(_category, s_categories, GUILayout.Height(26));
            GUILayout.Label("What do you want to tell us?");
            _text = GUILayout.TextArea(_text, 1500, GUILayout.Height(130));
            if (_feedbackShot != null) _includeShot = GUILayout.Toggle(_includeShot, "Include a screenshot of what I saw");
            GUILayout.Label("The build number and how long you played are added. Nothing else about you.", Wrapped());
            GUILayout.FlexibleSpace();
            GUILayout.BeginHorizontal();
            GUI.enabled = !string.IsNullOrWhiteSpace(_text);
            if (GUILayout.Button("Send", GUILayout.Height(30))) SendFeedback();
            GUI.enabled = true;
            if (GUILayout.Button("Cancel", GUILayout.Height(30))) { CloseUi(); _feedbackShot = null; }
            GUILayout.EndHorizontal();
        }

        void DrawBug()
        {
            GUILayout.Label("Saved on this PC: " + (_bugDir ?? ""), Wrapped());
            GUILayout.Label("Includes: " + string.Join(", ", _bugReport.files.Concat(_bugClip != null && !_bugClip.Done ? new[] { "clip (saving...)" } : new string[0])) + "; scene, position and settings are in report.json.", Wrapped());
            GUILayout.Label("Anything to add? What did you expect to happen?");
            _text = GUILayout.TextArea(_text, 1500, GUILayout.Height(120));
            GUILayout.FlexibleSpace();
            bool clipPending = _bugClip != null && !_bugClip.Done && Time.unscaledTime - _bugClipSince < 25f;
            GUILayout.BeginHorizontal();
            GUI.enabled = Config.HasEndpoint && !clipPending;
            if (GUILayout.Button(clipPending ? "Send (clip is saving...)" : Config.HasEndpoint ? "Send to the developers" : "Send (no address set)", GUILayout.Height(30))) FinishBug(true);
            GUI.enabled = true;
            if (GUILayout.Button("Keep on my PC", GUILayout.Height(30))) FinishBug(false);
            GUILayout.EndHorizontal();
        }

        void FinishBug(bool send)
        {
            _bugReport.text = Redactor.Scrub(_text);
            PollBugClip();
            ReportFolder.Write(_bugDir, _bugReport);
            string dir = _bugDir;
            CloseUi();
            if (send)
            {
                Toast("Sending your bug report...");
                QueueUpload(dir, r => Toast(r.ok ? "Bug report sent. Thank you!" : "Could not send it yet: " + r.message + " It is kept and will be retried."));
            }
            else Toast("Bug report saved: " + dir, 8f);
        }

        void DrawSurvey()
        {
            GUILayout.Label("How fun was it? (1 = not at all, 5 = a lot)");
            GUILayout.BeginHorizontal();
            for (int i = 1; i <= 5; i++)
            {
                bool on = _fun == i;
                if (GUILayout.Toggle(on, i.ToString(), GUI.skin.button, GUILayout.Height(30)) && !on) _fun = i;
            }
            GUILayout.EndHorizontal();
            GUILayout.Label("What was confusing?");
            _confusing = GUILayout.TextArea(_confusing, 600, GUILayout.Height(70));
            GUILayout.Label("What made you laugh?");
            _laugh = GUILayout.TextArea(_laugh, 600, GUILayout.Height(70));
            GUILayout.FlexibleSpace();
            GUILayout.BeginHorizontal();
            GUI.enabled = _fun > 0;
            if (GUILayout.Button(Config.HasEndpoint ? "Send and quit" : "Save and quit", GUILayout.Height(30))) SendSurvey();
            GUI.enabled = true;
            if (GUILayout.Button("Skip", GUILayout.Height(30))) CloseUi();
            GUILayout.EndHorizontal();
        }

        void DrawHud()
        {
            const float w = 330, h = 118;
            var rect = new Rect(8, 8, w, h);
            var prev = GUI.color;
            GUI.color = new Color(0, 0, 0, 0.55f);
            GUI.DrawTexture(rect, White);
            GUI.color = prev;
            var s = Frames;
            var sb = new StringBuilder();
            sb.Append("fps ").Append(s.AvgFps.ToString("0")).Append("   1% low ").Append(s.LowFps.ToString("0")).Append("   frame ").Append(s.LastMs.ToString("0.0")).Append(" ms (worst ").Append(s.WorstMs.ToString("0")).Append(")\n");
            sb.Append("memory ").Append(s.MemoryMiB.ToString("0")).Append(" MiB (managed ").Append(s.ManagedMiB.ToString("0")).Append(", peak ").Append(s.PeakMemoryMiB.ToString("0")).Append(")\n");
            sb.Append("build ").Append(PlaytestBuildInfo.Id).Append("  copy ").Append(PlaytestInstance.Index).Append('/').Append(PlaytestInstance.Count).Append('\n');
            string rec = Playtest.ClipSource?.Status;
            if (!string.IsNullOrEmpty(rec)) sb.Append(rec);
            GUI.Label(new Rect(rect.x + 6, rect.y + 2, w - 12, 62), sb.ToString(), HudStyle());
            // frame time bars, 33 ms is full height
            int n = Mathf.Min(s.RecentCount, (int)w - 12);
            float baseY = rect.yMax - 6, maxH = 44f;
            for (int i = 0; i < n; i++)
            {
                float ms = s.Recent(s.RecentCount - n + i);
                float bar = Mathf.Clamp01(ms / 33.3f) * maxH;
                GUI.color = ms <= 17f ? new Color(0.35f, 0.85f, 0.4f) : ms <= 33.4f ? new Color(0.95f, 0.8f, 0.25f) : new Color(0.95f, 0.3f, 0.25f);
                GUI.DrawTexture(new Rect(rect.x + 6 + i, baseY - bar, 1f, Mathf.Max(1f, bar)), White);
            }
            GUI.color = prev;
        }

        static GUIStyle s_hud;
        static GUIStyle HudStyle()
        {
            if (s_hud != null) return s_hud;
            s_hud = new GUIStyle(GUI.skin.label) { fontSize = 12, richText = false };
            s_hud.normal.textColor = Color.white;
            return s_hud;
        }
    }
}
