// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.IO;
using System.Linq;
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.Networking;
using UnityEngine.UIElements;

namespace Ages.Playtest.Editor
{
    /// <summary>The playtest kit in one window: local copies for co-op, where reports go, builds for testers and the numbers they sent back.</summary>
    [AgesCapture(760, 900)]
    public sealed class PlaytestWindow : AgesWindow
    {
        const string P = "AgesPlaytest.";
        PlaytestConfig _endpoint;
        PlaytestBuildSpec _spec = new PlaytestBuildSpec();
        Label _launchStatus, _endpointStatus, _buildStatus, _results;
        TextField _exe;
        int _copies = 2;
        Button[] _copyButtons;

        protected override string DocsUrl => PlaytestActions.Docs;
        protected override int RefreshMs => 1000;

        [MenuItem("Window/AGES/Playtest Kit/Playtest Kit", priority = 70)]
        [AgesTool(PlaytestActions.Package, "Playtest Kit", Description = "Run local copies, set where reports go, build playtest builds and read the results.", Order = 10)]
        public static void Open() => GetWindow<PlaytestWindow>().Show();

        protected override void BuildContent(VisualElement content)
        {
            _endpoint = PlaytestEndpointFile.Load();
            _spec.gameName = EditorPrefs.GetString(P + "name", PlaytestBuilder.DefaultGameName());
            _spec.outputRoot = EditorPrefs.GetString(P + "out", "Builds/Playtest");
            _spec.windows = EditorPrefs.GetBool(P + "win", true);
            _spec.linux = EditorPrefs.GetBool(P + "lin", true);
            _spec.playtestName = EditorPrefs.GetString(P + "title", "");
            _spec.steamAppId = EditorPrefs.GetString(P + "steamApp", "");
            _spec.steamDepotWindows = EditorPrefs.GetString(P + "steamWin", "");
            _spec.steamDepotLinux = EditorPrefs.GetString(P + "steamLin", "");
            _spec.hudOnStart = EditorPrefs.GetBool(P + "hud", false);
            _copies = EditorPrefs.GetInt(P + "copies", 2);

            var scroll = new ScrollView();
            scroll.style.flexGrow = 1;
            content.Add(scroll);
            scroll.Add(LocalSection());
            scroll.Add(EndpointSection());
            scroll.Add(BuildSection());
            scroll.Add(ResultsSection());
        }

        // ---- local copies ----

        VisualElement LocalSection()
        {
            var s = new AgesSection("Local copies for co-op testing", "playtest.local", true);
            s.Add(Muted("Start 2 to 4 copies of a built game on this PC. Copy 1 is the host; the others are clients. The game reads PlaytestInstance (role, port, address) to start or join."));
            var row = new VisualElement(); row.AddToClassList("ages-row");
            row.Add(new Label("Copies"));
            _copyButtons = new Button[3];
            for (int i = 0; i < 3; i++)
            {
                int n = i + 2;
                _copyButtons[i] = new Button(() => { _copies = n; EditorPrefs.SetInt(P + "copies", n); RefreshCopyButtons(); }) { text = n.ToString() };
                row.Add(_copyButtons[i]);
            }
            s.Add(row);
            RefreshCopyButtons();
            _exe = new TextField("Game program") { value = EditorPrefs.GetString(PlaytestLauncher.ExePref, ""), tooltip = "The built player to start. Use Build for this PC to make one." };
            _exe.RegisterValueChangedCallback(e => EditorPrefs.SetString(PlaytestLauncher.ExePref, e.newValue));
            s.Add(_exe);
            var port = new IntegerField("Port") { value = EditorPrefs.GetInt(P + "port", 7777) };
            port.RegisterValueChangedCallback(e => EditorPrefs.SetInt(P + "port", e.newValue));
            s.Add(port);
            var extra = new TextField("Extra arguments") { value = EditorPrefs.GetString(P + "extra", "") };
            extra.RegisterValueChangedCallback(e => EditorPrefs.SetString(P + "extra", e.newValue));
            s.Add(extra);
            var buttons = new VisualElement(); buttons.AddToClassList("ages-row");
            var launch = new Button(Launch) { text = "Launch copies" }; launch.AddToClassList("ages-primary");
            buttons.Add(launch);
            buttons.Add(new Button(() => { PlaytestLauncher.StopAll(); Refresh(); }) { text = "Stop copies", tooltip = "Closes only the copies started here." });
            buttons.Add(new Button(BuildLocal) { text = "Build for this PC", tooltip = "Builds the current platform into Builds/Playtest/local." });
            s.Add(buttons);
            _launchStatus = Muted("");
            s.Add(_launchStatus);
            var mppm = new VisualElement(); mppm.AddToClassList("ages-row");
            bool have = PlaytestLauncher.MultiplayerPlayModeInstalled();
            mppm.Add(new Label("Multiplayer Play Mode: " + (have ? "installed" : "not installed")));
            mppm.Add(have ? new Button(PlaytestLauncher.OpenMultiplayerPlayMode) { text = "Open" } : new Button(PlaytestLauncher.InstallMultiplayerPlayMode) { text = "Install", tooltip = "Adds com.unity.multiplayer.playmode: virtual players inside the editor, without a build." });
            s.Add(mppm);
            return s;
        }

        void RefreshCopyButtons()
        {
            if (_copyButtons == null) return;
            for (int i = 0; i < _copyButtons.Length; i++) _copyButtons[i].style.unityFontStyleAndWeight = _copies == i + 2 ? FontStyle.Bold : FontStyle.Normal;
        }

        void Launch()
        {
            try
            {
                string logs = Path.Combine(Path.GetDirectoryName(_exe.value) ?? ".", "copy-logs");
                PlaytestLauncher.Launch(_exe.value, _copies, EditorPrefs.GetInt(P + "port", 7777), EditorPrefs.GetString(P + "extra", ""), logs);
                ShowNotification(new GUIContent("Started " + _copies + " copies"));
            }
            catch (Exception e) { _launchStatus.text = "Could not start: " + e.Message; }
            Refresh();
        }

        void BuildLocal()
        {
            var target = Application.platform == RuntimePlatform.WindowsEditor ? BuildTarget.StandaloneWindows64 : BuildTarget.StandaloneLinux64;
            var spec = new PlaytestBuildSpec { outputRoot = "Builds/Playtest/local", windows = target == BuildTarget.StandaloneWindows64, linux = target == BuildTarget.StandaloneLinux64, zip = false, gameName = _spec.gameName, buildId = "local", development = true };
            _launchStatus.text = "Building... the editor is busy until it finishes.";
            EditorApplication.delayCall += () =>
            {
                var r = PlaytestBuilder.Build(spec);
                if (r.ok)
                {
                    string dir = Directory.GetDirectories(r.folder).FirstOrDefault(d => !d.EndsWith("steam"));
                    string exe = dir == null ? null : Directory.GetFiles(dir).FirstOrDefault(f => f.EndsWith(".exe") || f.EndsWith(".x86_64"));
                    if (exe != null) { _exe.value = exe; EditorPrefs.SetString(PlaytestLauncher.ExePref, exe); }
                    _launchStatus.text = "Built: " + exe;
                }
                else _launchStatus.text = "Build failed: " + r.error;
            };
        }

        // ---- endpoint ----

        VisualElement EndpointSection()
        {
            var s = new AgesSection("Where reports go", "playtest.endpoint", true);
            s.Add(Muted("Saved in your own config file, outside this project, so it is never committed:\n" + PlaytestEndpointFile.DefaultPath));
            var hook = new TextField("Discord webhook") { value = _endpoint.webhookUrl, isPasswordField = true, tooltip = "Server settings > Integrations > Webhooks > New Webhook > Copy Webhook URL. Anyone with a build can read it, so use a channel you can delete and rotate it after the playtest." };
            hook.RegisterValueChangedCallback(e => _endpoint.webhookUrl = e.newValue.Trim());
            s.Add(hook);
            var url = new TextField("Receiver address") { value = _endpoint.endpointUrl, tooltip = "Optional: your own receiver (Tools~/receiver/playtest_receiver.py), for example https://playtest.example.com" };
            url.RegisterValueChangedCallback(e => _endpoint.endpointUrl = e.newValue.Trim());
            s.Add(url);
            var token = new TextField("Receiver token") { value = _endpoint.endpointToken, isPasswordField = true };
            token.RegisterValueChangedCallback(e => _endpoint.endpointToken = e.newValue.Trim());
            s.Add(token);
            var max = new FloatField("Largest upload (MiB)") { value = _endpoint.maxUploadMiB };
            max.RegisterValueChangedCallback(e => _endpoint.maxUploadMiB = Mathf.Max(0.5f, e.newValue));
            s.Add(max);
            var row = new VisualElement(); row.AddToClassList("ages-row");
            var save = new Button(() => { PlaytestEndpointFile.Save(_endpoint); _endpointStatus.text = "Saved."; }) { text = "Save" }; save.AddToClassList("ages-primary");
            row.Add(save);
            row.Add(new Button(SendTest) { text = "Send a test message" });
            row.Add(new Button(PlaytestActions.OpenReports) { text = "Open data folder" });
            s.Add(row);
            _endpointStatus = Muted(_endpoint.HasEndpoint ? "An address is set." : "No address is set: playtest builds keep reports on the tester's PC.");
            s.Add(_endpointStatus);
            return s;
        }

        void SendTest()
        {
            if (!_endpoint.HasEndpoint) { _endpointStatus.text = "Set a webhook or receiver address first."; return; }
            PlaytestEndpointFile.Save(_endpoint);
            string dir = Path.Combine(Path.GetTempPath(), "ages-playtest-test-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(dir);
            var r = new PlaytestReport { kind = "feedback", category = "test", text = "Test message from the AGES Playtest Kit window. If you can read this, reports will arrive.", buildId = "editor", sessionId = "test", createdUtc = DateTime.UtcNow.ToString("o") };
            ReportFolder.Write(dir, r);
            _endpointStatus.text = "Sending...";
            var routine = ReportUploader.Send(dir, _endpoint, res => { _endpointStatus.text = res.ok ? "Test message sent." : "Failed: " + res.message; try { Directory.Delete(dir, true); } catch { } });
            EditorCoroutine.Run(routine);
        }

        // ---- build ----

        VisualElement BuildSection()
        {
            var s = new AgesSection("Build for testers", "playtest.build", true);
            s.Add(Muted("Makes a build per platform with a build id (date and commit), the endpoint config, a README for testers, a zip (tar.gz for Linux) and a Steam Playtest upload folder."));
            var name = new TextField("Game name") { value = _spec.gameName };
            name.RegisterValueChangedCallback(e => { _spec.gameName = e.newValue; EditorPrefs.SetString(P + "name", e.newValue); });
            s.Add(name);
            var title = new TextField("Playtest name") { value = _spec.playtestName, tooltip = "Shown in feedback messages, for example Playtest 3." };
            title.RegisterValueChangedCallback(e => { _spec.playtestName = e.newValue; EditorPrefs.SetString(P + "title", e.newValue); });
            s.Add(title);
            var out_ = new TextField("Output folder") { value = _spec.outputRoot };
            out_.RegisterValueChangedCallback(e => { _spec.outputRoot = e.newValue; EditorPrefs.SetString(P + "out", e.newValue); });
            s.Add(out_);
            var row = new VisualElement(); row.AddToClassList("ages-row");
            var win = new Toggle("Windows") { value = _spec.windows };
            win.RegisterValueChangedCallback(e => { _spec.windows = e.newValue; EditorPrefs.SetBool(P + "win", e.newValue); });
            var lin = new Toggle("Linux") { value = _spec.linux };
            lin.RegisterValueChangedCallback(e => { _spec.linux = e.newValue; EditorPrefs.SetBool(P + "lin", e.newValue); });
            var hud = new Toggle("fps display on at start") { value = _spec.hudOnStart };
            hud.RegisterValueChangedCallback(e => { _spec.hudOnStart = e.newValue; EditorPrefs.SetBool(P + "hud", e.newValue); });
            row.Add(win); row.Add(lin); row.Add(hud);
            s.Add(row);
            var steam = new AgesSection("Steam Playtest ids (optional)", "playtest.steam", false);
            var app = new TextField("App id") { value = _spec.steamAppId };
            app.RegisterValueChangedCallback(e => { _spec.steamAppId = e.newValue.Trim(); EditorPrefs.SetString(P + "steamApp", _spec.steamAppId); });
            var dw = new TextField("Windows depot id") { value = _spec.steamDepotWindows };
            dw.RegisterValueChangedCallback(e => { _spec.steamDepotWindows = e.newValue.Trim(); EditorPrefs.SetString(P + "steamWin", _spec.steamDepotWindows); });
            var dl = new TextField("Linux depot id") { value = _spec.steamDepotLinux };
            dl.RegisterValueChangedCallback(e => { _spec.steamDepotLinux = e.newValue.Trim(); EditorPrefs.SetString(P + "steamLin", _spec.steamDepotLinux); });
            steam.Add(app); steam.Add(dw); steam.Add(dl);
            s.Add(steam);
            var buttons = new VisualElement(); buttons.AddToClassList("ages-row");
            var build = new Button(RunBuild) { text = "Build playtest builds" }; build.AddToClassList("ages-primary");
            buttons.Add(build);
            buttons.Add(new Button(() => { Directory.CreateDirectory(OutputFull()); EditorUtility.RevealInFinder(OutputFull()); }) { text = "Open output folder" });
            s.Add(buttons);
            _buildStatus = Muted("");
            s.Add(_buildStatus);
            return s;
        }

        string OutputFull() => Path.GetFullPath(Path.IsPathRooted(_spec.outputRoot) ? _spec.outputRoot : Path.Combine(Application.dataPath, "..", _spec.outputRoot));

        void RunBuild()
        {
            PlaytestEndpointFile.Save(_endpoint);
            _buildStatus.text = "Building... the editor is busy until it finishes.";
            EditorApplication.delayCall += () =>
            {
                var r = PlaytestBuilder.Build(_spec);
                _buildStatus.text = r.ok
                    ? "Build " + r.buildId + " is in " + r.folder + (r.notes.Count > 0 ? "\n" + string.Join("\n", r.notes) : "")
                    : "Build failed: " + r.error + (r.notes.Count > 0 ? "\n" + string.Join("\n", r.notes) : "");
            };
        }

        // ---- results ----

        VisualElement ResultsSection()
        {
            var s = new AgesSection("What testers sent", "playtest.results", false);
            s.Add(Muted("Point this at a folder of telemetry .json files (from your receiver, or downloaded from Discord) to see where players quit, fails per job, fun and fps."));
            var folder = new TextField("Folder") { value = EditorPrefs.GetString(P + "results", PlaytestPaths.Telemetry) };
            folder.RegisterValueChangedCallback(e => EditorPrefs.SetString(P + "results", e.newValue));
            s.Add(folder);
            var go = new Button(() => _results.text = TelemetryAggregate.Format(TelemetryAggregate.FromFolder(folder.value))) { text = "Summarize" };
            s.Add(go);
            _results = new Label { style = { whiteSpace = WhiteSpace.Pre } };
            _results.AddToClassList("ages-mono");
            s.Add(_results);
            return s;
        }

        static Label Muted(string text)
        {
            var l = new Label(text) { style = { whiteSpace = WhiteSpace.Normal } };
            l.AddToClassList("ages-muted");
            return l;
        }

        protected override void OnRefresh()
        {
            if (_launchStatus == null) return;
            int running = PlaytestLauncher.RunningCount();
            if (running > 0) _launchStatus.text = running + " copies running.";
        }
    }

    /// <summary>Runs an IEnumerator on the editor's update loop (UnityWebRequest needs it outside Play mode). Waits for the AsyncOperations it yields.</summary>
    public static class EditorCoroutine
    {
        public static void Run(IEnumerator routine, Action done = null)
        {
            void Step()
            {
                if (routine.Current is AsyncOperation op && !op.isDone) return;
                bool more;
                try { more = routine.MoveNext(); } catch (Exception e) { Debug.LogException(e); more = false; }
                if (!more) { EditorApplication.update -= Step; done?.Invoke(); }
            }
            EditorApplication.update += Step;
        }
    }
}
