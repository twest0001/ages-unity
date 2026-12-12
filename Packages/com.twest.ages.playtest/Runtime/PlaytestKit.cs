// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.SceneManagement;

namespace Ages.Playtest
{
    /// <summary>
    /// The playtest kit in a running game: HUD, bug report key, feedback button, end-of-session survey, telemetry and uploads.
    /// It starts by itself in a build that has an <c>ages-playtest.json</c>, or when this component is in a scene.
    /// </summary>
    [AddComponentMenu("AGES/Playtest Kit/Playtest Kit")]
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(-1000)]
    [Icon("Packages/com.twest.ages.playtest/Editor/Icons/PlaytestKit.png")]
    [HelpURL("https://github.com/twest0001/UnrealSystems2Unity/blob/main/Packages/com.twest.ages.playtest/Documentation~/index.md")]
    public sealed partial class PlaytestKit : MonoBehaviour
    {
        [Tooltip("Key that shows or hides the fps, frame time and memory HUD.")]
        public Key hudKey = Key.F3;

        [Tooltip("Key that saves a bug report: screenshot, log tail, scene, position, settings and the last clip.")]
        public Key bugKey = Key.F8;

        [Tooltip("Key that opens the feedback window.")]
        public Key feedbackKey = Key.F7;

        [Tooltip("The object whose position goes into reports (the player). Empty uses the main camera.")]
        public Transform subject;

        [Tooltip("Stop game time while a kit window is open. Leave off for network games: pausing one copy desynchronizes it.")]
        public bool pauseWhileOpen;

        [Tooltip("Ask the survey when the game closes in the editor too. Off by default so stopping Play mode is never blocked.")]
        public bool surveyInEditor;

        [Tooltip("Seconds between autosaves of the telemetry file.")]
        [Min(5f)] public float telemetryAutosaveSeconds = 30f;

        public static PlaytestKit Instance { get; private set; }

        /// <summary>Raised when the kit starts. Bridges use it to add their parts (the clip recorder).</summary>
        public static event Action<PlaytestKit> Started;
        public bool UiOpen => _state != UiState.None;
        public FrameStats Frames { get; } = new FrameStats();
        public TelemetryRecorder Telemetry { get; private set; }
        public PlaytestConfig Config => PlaytestConfig.Current;
        public bool HudVisible { get; set; }
        public bool? Consent => _consent == 1 ? true : _consent == 2 ? false : (bool?)null;

        const string ConsentKey = "ages.playtest.consent";
        int _consent;
        float _nextAutosave, _nextStats;
        bool _quitAllowed, _quitting;
        bool _asked;

        public static PlaytestKit Ensure()
        {
            if (Instance != null) return Instance;
            var existing = FindAnyObjectByType<PlaytestKit>();
            if (existing != null) return existing;
            var go = new GameObject("Playtest Kit");
            return go.AddComponent<PlaytestKit>();
        }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        static void EarlyLogHook()
        {
            if (WantsAutoStart()) LogTail.Install();
        }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.AfterSceneLoad)]
        static void AutoStart()
        {
            if (Instance == null && WantsAutoStart()) Ensure();
        }

        static bool WantsAutoStart()
        {
            if (Application.isEditor) return false;
            if (PlaytestInstance.IsMultiCopy) return true;
            foreach (var a in Environment.GetCommandLineArgs()) if (a == "-ages-playtest" || a == "-ages-selftest") return true;
            return PlaytestConfig.FileExists() || BuildFilePresent();
        }

        static bool BuildFilePresent()
        {
            try { return File.Exists(Path.Combine(Application.streamingAssetsPath, PlaytestConfig.BuildFileName)); }
            catch (Exception) { return false; }
        }

        void Awake()
        {
            if (Instance != null && Instance != this) { Destroy(gameObject); return; }
            Instance = this;
            DontDestroyOnLoad(gameObject);
            LogTail.Install();
            Telemetry = new TelemetryRecorder(PlaytestBuildInfo.Id);
            _consent = PlayerPrefs.GetInt(ConsentKey, 0);
            Telemetry.Enabled = _consent == 1;
            Telemetry.SceneChanged(SceneManager.GetActiveScene().name);
            SceneManager.activeSceneChanged += OnSceneChanged;
            HudVisible = Config.hudOnStart;
            Application.wantsToQuit += OnWantsToQuit;
            PlaytestInstance.ApplyWindowLayout();
            _nextAutosave = Time.realtimeSinceStartup + telemetryAutosaveSeconds;
            Started?.Invoke(this);
            Debug.Log($"[ages:playtest] build {PlaytestBuildInfo.Id}, session {Telemetry.Data.sessionId}, copy {PlaytestInstance.Index}/{PlaytestInstance.Count}, uploads {(Config.HasEndpoint ? "on" : "off")}");
        }

        void Start()
        {
            if (SelfTestRequested()) { StartCoroutine(SelfTest()); return; }
            if (Config.HasEndpoint) StartCoroutine(RetryUnsent());
            if (_consent == 0 && PlaytestInstance.Index == 1 && !Application.isEditor) StartCoroutine(AskConsentSoon());
        }

        void OnDestroy()
        {
            if (Instance != this) return;
            SceneManager.activeSceneChanged -= OnSceneChanged;
            Application.wantsToQuit -= OnWantsToQuit;
            Instance = null;
        }

        void OnApplicationQuit()
        {
            try { Telemetry?.Write(Frames, true); } catch (Exception) { }
        }

        void OnSceneChanged(Scene from, Scene to) => Telemetry.SceneChanged(to.name);

        IEnumerator AskConsentSoon()
        {
            yield return new WaitForSecondsRealtime(4f);
            while (_state != UiState.None) yield return null;
            OpenState(UiState.Consent);
        }

        public void SetConsent(bool yes)
        {
            _consent = yes ? 1 : 2;
            PlayerPrefs.SetInt(ConsentKey, _consent);
            PlayerPrefs.Save();
            Telemetry.Enabled = yes;
            if (yes) { Telemetry.SceneChanged(SceneManager.GetActiveScene().name); Telemetry.Event("consent", "yes"); }
        }

        void Update()
        {
            Frames.Add(Time.unscaledDeltaTime);
            float now = Time.realtimeSinceStartup;
            if (now >= _nextStats) { Frames.Update(); _nextStats = now + 0.4f; }
            var pos = CurrentPosition();
            if (pos.HasValue) Telemetry.SetPosition(pos.Value);
            if (Telemetry.Enabled && now >= _nextAutosave)
            {
                _nextAutosave = now + telemetryAutosaveSeconds;
                try { Telemetry.Write(Frames, false); } catch (Exception e) { Debug.LogWarning("[ages:playtest] telemetry not saved: " + e.Message); }
            }
            var kb = Keyboard.current;
            if (kb == null || _state != UiState.None) return;
            if (hudKey != Key.None && kb[hudKey].wasPressedThisFrame) HudVisible = !HudVisible;
            if (bugKey != Key.None && kb[bugKey].wasPressedThisFrame) BeginBugReport(null);
            if (feedbackKey != Key.None && kb[feedbackKey].wasPressedThisFrame) OpenFeedback();
        }

        public Vector3? CurrentPosition()
        {
            var provided = Playtest.PositionProvider?.Invoke();
            if (provided.HasValue) return provided;
            if (subject != null) return subject.position;
            var cam = Camera.main;
            return cam != null ? cam.transform.position : (Vector3?)null;
        }

        // ---- building a report ----

        PlaytestReport NewReport(string kind)
        {
            var r = new PlaytestReport
            {
                kind = kind,
                buildId = PlaytestBuildInfo.Id,
                playtestName = Config.playtestName,
                sessionId = Telemetry.Data.sessionId,
                createdUtc = DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ"),
                copy = PlaytestInstance.Index,
                copies = PlaytestInstance.Count,
                scene = SceneManager.GetActiveScene().name,
                sessionSeconds = Mathf.Round(Time.realtimeSinceStartup),
                fps = Frames.Summary(),
                recentFps = Frames.AvgFps,
                recentLowFps = Frames.LowFps,
                memoryMiB = Frames.MemoryMiB,
                managedMiB = Frames.ManagedMiB,
                settings = MachineSettings.Capture(),
            };
            for (int i = 0; i < SceneManager.sceneCount; i++) r.loadedScenes.Add(SceneManager.GetSceneAt(i).name);
            var p = CurrentPosition();
            if (p.HasValue) r.position = FormatVector(p.Value);
            var cam = Camera.main;
            if (cam != null) r.cameraPosition = FormatVector(cam.transform.position) + " facing " + FormatVector(cam.transform.eulerAngles);
            r.checkpoint = Telemetry.CurrentCheckpoint;
            r.job = Telemetry.CurrentJob;
            try
            {
                var extra = Playtest.ExtraContext?.Invoke();
                if (extra != null) foreach (var kv in extra.Take(12)) r.extra.Add(new KeyValueText { key = Redactor.Scrub(kv.Key), value = Redactor.Scrub(kv.Value) });
            }
            catch (Exception e) { r.notes.Add("extra context failed: " + e.Message); }
            return r;
        }

        static string FormatVector(Vector3 v) => $"{v.x:0.0}, {v.y:0.0}, {v.z:0.0}";

        /// <summary>The end-of-frame screenshot as PNG bytes.</summary>
        IEnumerator Screenshot(Action<byte[]> done)
        {
            yield return new WaitForEndOfFrame();
            byte[] png = null;
            try
            {
                var tex = ScreenCapture.CaptureScreenshotAsTexture();
                png = tex.EncodeToPNG();
                Destroy(tex);
            }
            catch (Exception e) { Debug.LogWarning("[ages:playtest] screenshot failed: " + e.Message); }
            done(png);
        }

        // ---- sending ----

        public void QueueUpload(string dir, Action<UploadResult> done = null)
        {
            if (!Config.HasEndpoint) { done?.Invoke(new UploadResult { message = "No endpoint is configured; the report stays in the report folder." }); return; }
            StartCoroutine(ReportUploader.Send(dir, Config, r => { Debug.Log("[ages:playtest] upload: " + (r.ok ? "ok " : "failed: ") + r.message); done?.Invoke(r); }));
        }

        IEnumerator RetryUnsent()
        {
            yield return new WaitForSecondsRealtime(6f);
            foreach (var dir in ReportFolder.Unsent().Take(8))
            {
                bool finished = false;
                yield return ReportUploader.Send(dir, Config, r => finished = true);
                while (!finished) yield return null;
            }
        }
    }
}
