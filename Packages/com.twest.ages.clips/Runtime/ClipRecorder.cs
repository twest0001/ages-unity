// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Threading;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.Rendering;
using Debug = UnityEngine.Debug;

namespace Ages.Clips
{
    /// <summary>What a saved clip contains.</summary>
    public enum ClipOrientation { Both, Horizontal, Vertical }

    /// <summary>
    /// Keeps the last seconds of the game picture in a ring buffer and saves them as a clip on one key.
    /// The main thread only copies the screen into a small texture and asks the GPU for it a few frames later; compression to JPEG runs on
    /// two worker threads, so the cost per frame stays far below a millisecond (see <see cref="MainThreadMs"/>).
    /// </summary>
    [AddComponentMenu("AGES/Clips/Clip Recorder")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.clips/Editor/Icons/ClipRecorder.png")]
    [HelpURL("https://github.com/twest0001/UnrealSystems2Unity/blob/main/Packages/com.twest.ages.clips/Documentation~/index.md")]
    public sealed unsafe class ClipRecorder : MonoBehaviour
    {
        public ClipSettings settings = new ClipSettings();

        [Tooltip("The object the vertical 9:16 crop keeps in frame (the player, a vehicle). Empty keeps the middle of the screen.")]
        public Transform subject;

        [Tooltip("Camera used to find where the subject is on screen. Empty uses the main camera.")]
        public Camera subjectCamera;

        /// <summary>Raised on the main thread when a clip finished saving (or failed).</summary>
        public static event Action<ClipJob> ClipSaved;

        /// <summary>Gives a caption for a clip saved with the plain key (for example the name of the current job). Return null for none.</summary>
        public static Func<string> CaptionProvider;

        public static ClipRecorder Instance { get; private set; }

        public ClipRing Ring { get; } = new ClipRing();
        public bool Recording { get; private set; }
        public int CaptureWidth { get; private set; }
        public int CaptureHeight { get; private set; }
        public int VerticalWidth { get; private set; }
        public bool VerticalAvailable => VerticalWidth > 0;
        /// <summary>Average main-thread cost of the recorder per captured frame, in milliseconds (screen copy, readback request and callback).</summary>
        public float MainThreadMs => _mainMs;
        /// <summary>Average worker-thread time to compress one frame, in milliseconds.</summary>
        public float EncodeMs => _encodeMs;
        public int DroppedFrames { get; private set; }
        public ClipJob LastJob { get; private set; }
        public string LastMessage { get; private set; }
        public bool? FlipDetected => _flipKnown ? _flip : (bool?)null;

        const int PoolSize = 5;
        sealed class Slot
        {
            public NativeArray<byte> data;
            public int index, w, h, cropX, cropW;
            public double time;
            public bool flip;
            public Texture2D reference;
            public Action<AsyncGPUReadbackRequest> callback;
        }

        Slot[] _slots;
        readonly ConcurrentQueue<Slot> _free = new ConcurrentQueue<Slot>();
        readonly ConcurrentQueue<Slot> _work = new ConcurrentQueue<Slot>();
        readonly SemaphoreSlim _signal = new SemaphoreSlim(0);
        Thread[] _threads;
        volatile bool _stop;
        int _inFlight;

        RenderTexture _screen, _small;
        int _screenW, _screenH;
        double _next;
        Coroutine _loop;
        readonly WaitForEndOfFrame _endOfFrame = new WaitForEndOfFrame();

        bool _flip, _flipKnown;
        int _calibrationTries;

        float _mainMs, _encodeMs;
        float _cropCenter, _cropVelocity;
        bool _cropInit;
        float _lastSubjectX = 0.5f;

        readonly List<ClipJob> _jobs = new List<ClipJob>();
        string _toast;
        float _toastUntil;
        bool _captionOpen;
        string _captionText = "";
        bool _focusCaption;

        AudioRing _audio;
        ClipAudioTap _tap;
        float _nextTapCheck;

        /// <summary>True while the game's sound is being kept (there is an AudioListener and the setting is on).</summary>
        public bool AudioActive => _tap != null && _audio != null && _audio.Written > 0;
        /// <summary>The audio buffer (null when sound recording is off).</summary>
        public AudioRing AudioBuffer => _audio;

        void UpdateAudioTap()
        {
            if (!settings.recordAudio || !Recording) { DropAudioTap(); return; }
            int rate = AudioSettings.outputSampleRate;
            if (_audio == null || _audio.SampleRate != rate || _audio.CapacityFrames < rate * settings.bufferSeconds)
            {
                if (_tap != null) _tap.ring = null;
                _audio = new AudioRing(rate, settings.bufferSeconds + 5);
                if (_tap != null) _tap.ring = _audio;
            }
            var listener = FindFirstObjectByType<AudioListener>();
            if (listener == null || !listener.enabled) return;
            if (_tap != null && _tap.gameObject == listener.gameObject) return;
            DropAudioTap();
            _tap = listener.gameObject.GetComponent<ClipAudioTap>();
            if (_tap == null) _tap = listener.gameObject.AddComponent<ClipAudioTap>();
            _tap.ring = _audio;
        }

        void DropAudioTap()
        {
            if (_tap == null) return;
            _tap.ring = null;
            if (ClipAudioTap.Quitting) DestroyImmediate(_tap); else Destroy(_tap);
            _tap = null;
        }

        void OnApplicationQuit()
        {
            ClipAudioTap.Quitting = true;
            DropAudioTap();
        }

        void OnEnable()
        {
            ClipAudioTap.Quitting = false;
            Instance = this;
            FfmpegLocator.Prime(settings.ffmpegPath);
            StartWorkers();
            if (settings.recordOnStart) StartRecording();
        }

        void OnDisable()
        {
            StopRecording();
            DropAudioTap();
            StopWorkers();
            if (Instance == this) Instance = null;
        }

        void OnDestroy()
        {
            if (_small != null) { _small.Release(); Destroy(_small); }
            if (_screen != null) { _screen.Release(); Destroy(_screen); }
        }

        public void StartRecording()
        {
            if (Recording) return;
            Recording = true;
            _next = 0;
            _loop = StartCoroutine(CaptureLoop());
        }

        public void StopRecording()
        {
            Recording = false;
            if (_loop != null) { StopCoroutine(_loop); _loop = null; }
        }

        /// <summary>Forget everything buffered (for example when a new level starts).</summary>
        public void ClearBuffer() { Ring.Clear(); _audio?.Clear(); }

        // ---- capture ----

        System.Collections.IEnumerator CaptureLoop()
        {
            while (Recording)
            {
                yield return _endOfFrame;
                var sw = Stopwatch.StartNew();
                try { Capture(); }
                catch (Exception e) { Debug.LogWarning("[ages:clips] capture stopped: " + e.Message); Recording = false; }
                sw.Stop();
                _mainMs = Mathf.Lerp(_mainMs, (float)sw.Elapsed.TotalMilliseconds, 0.05f);
            }
        }

        void Capture()
        {
            Ring.MaxSeconds = settings.bufferSeconds;
            Ring.MaxBytes = settings.maxMemoryMiB * 1024L * 1024L;
            double now = Time.realtimeSinceStartupAsDouble;
            double interval = 1.0 / Mathf.Max(1, settings.framesPerSecond);
            if (now < _next) return;
            _next = now - _next > interval ? now + interval : _next + interval;

            int sw = Screen.width, sh = Screen.height;
            if (sw < 16 || sh < 16) return;
            int th = Mathf.Min(settings.captureHeight, sh) & ~1;
            int tw = Mathf.RoundToInt(th * (float)sw / sh) & ~1;
            if (_slots == null || tw != CaptureWidth || th != CaptureHeight) Rebuild(tw, th);
            if (_screen == null || _screenW != sw || _screenH != sh) MakeScreenTexture(sw, sh);

            if (!_free.TryDequeue(out var slot)) { DroppedFrames++; return; }

            ScreenCapture.CaptureScreenshotIntoRenderTexture(_screen);
            Graphics.Blit(_screen, _small);

            slot.time = now; slot.w = tw; slot.h = th; slot.flip = _flip;
            ComputeCrop(slot, tw, th, (float)interval);
            if (!_flipKnown && _calibrationTries < 15)
            {
                _calibrationTries++;
                slot.reference = ScreenCapture.CaptureScreenshotAsTexture();
            }
            Interlocked.Increment(ref _inFlight);
            var data = slot.data;
            AsyncGPUReadback.RequestIntoNativeArray(ref data, _small, 0, TextureFormat.RGBA32, slot.callback);
        }

        void ComputeCrop(Slot slot, int tw, int th, float dt)
        {
            slot.cropW = 0;
            if (!settings.recordVertical) return;
            int cw = Mathf.RoundToInt(th * 9f / 16f) & ~1;
            if (cw >= tw || cw < 16) return;
            float target = 0.5f;
            if (subject != null)
            {
                var cam = subjectCamera != null ? subjectCamera : Camera.main;
                if (cam != null)
                {
                    var v = cam.WorldToViewportPoint(subject.position);
                    if (v.z > 0f) _lastSubjectX = Mathf.Clamp01(v.x);
                }
                target = _lastSubjectX;
            }
            float subjectPx = target * tw;
            if (!_cropInit) { _cropCenter = subjectPx; _cropInit = true; }
            _cropCenter = Mathf.SmoothDamp(_cropCenter, subjectPx, ref _cropVelocity, settings.cropFollowSeconds, float.PositiveInfinity, dt);
            // never let the subject get closer than 15% of the crop width to its edge
            float limit = cw * 0.35f;
            _cropCenter = Mathf.Clamp(_cropCenter, subjectPx - limit, subjectPx + limit);
            int x = Mathf.RoundToInt(_cropCenter - cw / 2f);
            slot.cropX = Mathf.Clamp(x, 0, tw - cw) & ~1;
            slot.cropW = cw;
            VerticalWidth = cw;
        }

        void MakeScreenTexture(int w, int h)
        {
            if (_screen != null) { _screen.Release(); Destroy(_screen); }
            _screen = new RenderTexture(w, h, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { name = "ClipScreen" };
            _screen.Create();
            _screenW = w; _screenH = h;
        }

        void Rebuild(int tw, int th)
        {
            DrainAll();
            if (_slots != null) foreach (var s in _slots) if (s.data.IsCreated) s.data.Dispose();
            while (_free.TryDequeue(out _)) { }
            _slots = new Slot[PoolSize];
            for (int i = 0; i < PoolSize; i++)
            {
                var s = new Slot { index = i, data = new NativeArray<byte>(tw * th * 4, Allocator.Persistent, NativeArrayOptions.UninitializedMemory) };
                s.callback = req => OnReadback(s, req);
                _slots[i] = s;
                _free.Enqueue(s);
            }
            if (_small != null) { _small.Release(); Destroy(_small); }
            _small = new RenderTexture(tw, th, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { name = "ClipSmall", filterMode = FilterMode.Bilinear };
            _small.Create();
            CaptureWidth = tw; CaptureHeight = th;
            VerticalWidth = 0;
            _cropInit = false;
            Ring.Clear();
        }

        void DrainAll()
        {
            AsyncGPUReadback.WaitAllRequests();
            var sw = Stopwatch.StartNew();
            while (Volatile.Read(ref _inFlight) > 0 && sw.ElapsedMilliseconds < 3000)
            {
                // readback callbacks are delivered from the main thread's update; WaitAllRequests above ran them
                Thread.Sleep(1);
            }
        }

        void OnReadback(Slot slot, AsyncGPUReadbackRequest req)
        {
            var sw = Stopwatch.StartNew();
            if (req.hasError || _stop || !slot.data.IsCreated)
            {
                if (slot.reference != null) { Destroy(slot.reference); slot.reference = null; }
                Interlocked.Decrement(ref _inFlight);
                _free.Enqueue(slot);
                return;
            }
            if (slot.reference != null)
            {
                int decision = OrientationCheck.Decide(slot.reference, (byte*)slot.data.GetUnsafeReadOnlyPtr(), slot.w, slot.h);
                Destroy(slot.reference); slot.reference = null;
                if (decision >= 0)
                {
                    _flipKnown = true;
                    bool flip = decision == 1;
                    if (flip != _flip) { _flip = flip; Ring.Clear(); }
                    slot.flip = _flip;
                }
            }
            _work.Enqueue(slot);
            _signal.Release();
            sw.Stop();
            _mainMs += (float)sw.Elapsed.TotalMilliseconds * 0.05f;
        }

        // ---- workers ----

        void StartWorkers()
        {
            _stop = false;
            _threads = new Thread[2];
            for (int i = 0; i < _threads.Length; i++)
            {
                _threads[i] = new Thread(Work) { IsBackground = true, Name = "AGES clip encoder " + i, Priority = System.Threading.ThreadPriority.BelowNormal };
                _threads[i].Start(Mathf.Clamp(settings.jpegQuality, 1, 100));
            }
        }

        void StopWorkers()
        {
            _stop = true;
            if (_threads != null) { _signal.Release(_threads.Length); foreach (var t in _threads) t.Join(2000); }
            _threads = null;
            if (_slots != null)
            {
                AsyncGPUReadback.WaitAllRequests();
                foreach (var s in _slots) if (s.data.IsCreated) s.data.Dispose();
                _slots = null;
            }
            CaptureWidth = CaptureHeight = 0;
        }

        void Work(object q)
        {
            var enc = new JpegEncoder((int)q);
            while (true)
            {
                _signal.Wait();
                if (_stop) return;
                if (!_work.TryDequeue(out var slot)) continue;
                var t0 = Stopwatch.GetTimestamp();
                try
                {
                    var frame = new ClipFrame { time = slot.time, width = slot.w, height = slot.h };
                    byte* p = (byte*)slot.data.GetUnsafeReadOnlyPtr();
                    frame.full = enc.Encode(p, slot.w, slot.h, 0, 0, slot.w, slot.h, slot.flip);
                    if (slot.cropW > 0)
                    {
                        frame.vertWidth = slot.cropW;
                        frame.vertical = enc.Encode(p, slot.w, slot.h, slot.cropX, 0, slot.cropW, slot.h, slot.flip);
                    }
                    Ring.Add(frame);
                }
                catch (Exception) { /* a bad frame is skipped */ }
                float ms = (float)((Stopwatch.GetTimestamp() - t0) * 1000.0 / Stopwatch.Frequency);
                _encodeMs = Mathf.Lerp(_encodeMs, ms, 0.05f);
                Interlocked.Decrement(ref _inFlight);
                _free.Enqueue(slot);
            }
        }

        // ---- saving ----

        /// <summary>Folder clips are saved to.</summary>
        public string OutputFolder => ClipPaths.Folder(settings);

        /// <summary>Saves the buffered seconds as a clip. Returns at once; the files are written in the background.</summary>
        public ClipJob SaveClip(string caption = null, ClipOrientation orientation = ClipOrientation.Both, float seconds = -1f)
        {
            if (seconds <= 0f) seconds = settings.bufferSeconds;
            var request = new ClipRequest
            {
                caption = caption,
                ffmpegPath = settings.ffmpegPath,
                crf = settings.mp4Crf,
                basePath = ClipPaths.NewBasePath(settings, caption),
                info = $"scene={UnityEngine.SceneManagement.SceneManager.GetActiveScene().name}; subject={(subject != null ? subject.name : "none")}; size={CaptureWidth}x{CaptureHeight}",
            };
            request.audioKbps = settings.audioKbps;
            if (settings.recordAudio && _audio != null && _audio.Written > 0)
            {
                var ring = _audio;
                long written = ring.Written;
                double nowTime = Time.realtimeSinceStartupAsDouble;
                request.audio = (first, last) => ring.ReadForVideo(first, last, nowTime, written);
            }
            if (orientation != ClipOrientation.Vertical) request.horizontal = Ring.Snapshot(seconds);
            if (orientation != ClipOrientation.Horizontal && settings.recordVertical) request.vertical = Ring.Snapshot(seconds, true);
            if ((request.horizontal == null || request.horizontal.Length == 0) && (request.vertical == null || request.vertical.Length == 0))
            {
                var failed = new ClipJob { State = ClipJobState.Failed, Error = "The buffer is empty: nothing to save yet.", Caption = caption };
                Finish(failed);
                return failed;
            }
            var job = ClipExporter.Start(request);
            _jobs.Add(job);
            LastJob = job;
            LastMessage = "Saving clip...";
            return job;
        }

        void Finish(ClipJob job)
        {
            job.Reported = true;
            LastJob = job;
            if (job.State == ClipJobState.Done)
            {
                LastMessage = $"Clip saved: {Path.GetFileName(job.Primary)} ({job.Seconds:0.#} s)";
                if (!string.IsNullOrEmpty(job.Note)) Debug.Log("[ages:clips] " + job.Note);
            }
            else LastMessage = "Clip not saved: " + job.Error;
            Debug.Log("[ages:clips] " + LastMessage + (job.Primary != null ? "  " + job.Primary : ""));
            _toast = LastMessage;
            _toastUntil = Time.unscaledTime + 4f;
            ClipSaved?.Invoke(job);
        }

        // ---- input and small UI ----

        void Update()
        {
            if (Time.unscaledTime >= _nextTapCheck) { _nextTapCheck = Time.unscaledTime + 1f; UpdateAudioTap(); }
            for (int i = _jobs.Count - 1; i >= 0; i--)
                if (_jobs[i].State != ClipJobState.Running) { Finish(_jobs[i]); _jobs.RemoveAt(i); }

            var kb = Keyboard.current;
            if (kb == null || _captionOpen) return;
            var key = settings.saveKey == Key.None ? null : kb[settings.saveKey];
            if (key != null && key.wasPressedThisFrame)
            {
                if (kb.shiftKey.isPressed) { _captionOpen = true; _captionText = ""; _focusCaption = true; }
                else SaveClip(CaptionProvider?.Invoke());
            }
        }

        void OnGUI()
        {
            if (_captionOpen)
            {
                var e = Event.current;
                if (e.type == EventType.KeyDown && e.keyCode == KeyCode.Escape) { _captionOpen = false; e.Use(); return; }
                if (e.type == EventType.KeyDown && (e.keyCode == KeyCode.Return || e.keyCode == KeyCode.KeypadEnter))
                {
                    _captionOpen = false;
                    SaveClip(_captionText);
                    e.Use();
                    return;
                }
                float w = Mathf.Min(520f, Screen.width - 40f);
                var box = new Rect((Screen.width - w) / 2f, Screen.height * 0.35f, w, 78f);
                GUI.Box(box, "Caption for the clip (Enter saves, Esc cancels)");
                GUI.SetNextControlName("ages-caption");
                _captionText = GUI.TextField(new Rect(box.x + 10, box.y + 34, w - 20, 28), _captionText, 120);
                if (_focusCaption) { GUI.FocusControl("ages-caption"); if (e.type == EventType.Repaint) _focusCaption = false; }
            }
            if (settings.showToast && _toast != null && Time.unscaledTime < _toastUntil)
            {
                var style = GUI.skin.box;
                var content = new GUIContent(_toast);
                var size = style.CalcSize(content);
                GUI.Box(new Rect(Screen.width - size.x - 24, 16, size.x + 12, size.y + 8), content);
            }
        }
    }

    /// <summary>Where clips go and how they are named.</summary>
    public static class ClipPaths
    {
        public static string Folder(ClipSettings s)
        {
            string env = Environment.GetEnvironmentVariable("AGES_CLIPS_DIR");
            if (!string.IsNullOrWhiteSpace(env)) return env;
            if (!string.IsNullOrWhiteSpace(s.folder)) return s.folder;
            string videos = "";
            try { videos = Environment.GetFolderPath(Environment.SpecialFolder.MyVideos); } catch { }
            if (string.IsNullOrEmpty(videos) || !Directory.Exists(videos)) videos = Application.persistentDataPath;
            return Path.Combine(Path.Combine(videos, "AGES Clips"), Safe(Application.productName));
        }

        public static string NewBasePath(ClipSettings s, string caption)
        {
            string slug = ClipExporter.Slug(caption);
            string name = Safe(Application.productName) + "_" + DateTime.Now.ToString("yyyyMMdd-HHmmss") + (slug.Length > 0 ? "_" + slug : "");
            return Path.Combine(Folder(s), name);
        }

        static string Safe(string n)
        {
            if (string.IsNullOrWhiteSpace(n)) return "Game";
            foreach (char c in Path.GetInvalidFileNameChars()) n = n.Replace(c, '_');
            return n.Trim();
        }
    }

    /// <summary>Works out whether the readback of the screen copy is upside down by comparing it with a reference screenshot.</summary>
    public static unsafe class OrientationCheck
    {
        /// <summary>0 = the readback has the same row order as the reference, 1 = it is upside down, -1 = cannot tell (the picture is nearly symmetric).</summary>
        public static int Decide(Texture2D reference, byte* rgba, int w, int h)
        {
            var px = reference.GetPixels32();
            int rw = reference.width, rh = reference.height;
            long same = 0, flipped = 0;
            const int N = 24;
            for (int j = 0; j < N; j++)
                for (int i = 0; i < N; i++)
                {
                    float u = (i + 0.5f) / N, v = (j + 0.5f) / N;
                    int rx = Math.Min(rw - 1, (int)(u * rw)), ry = Math.Min(rh - 1, (int)(v * rh));
                    int gx = Math.Min(w - 1, (int)(u * w)), gy = Math.Min(h - 1, (int)(v * h));
                    int rv = px[ry * rw + rx].g;
                    int a = rgba[((long)gy * w + gx) * 4 + 1];
                    int b = rgba[((long)(h - 1 - gy) * w + gx) * 4 + 1];
                    same += Math.Abs(rv - a); flipped += Math.Abs(rv - b);
                }
            long total = Math.Max(1, same + flipped);
            if (Math.Abs(same - flipped) * 20 < total) return -1;
            return flipped < same ? 1 : 0;
        }

        /// <summary>The same decision for two plain RGBA arrays (tests): reference rows and readback rows.</summary>
        public static int DecideRaw(byte[] reference, byte[] readback, int w, int h)
        {
            long same = 0, flipped = 0;
            for (int y = 0; y < h; y += 2)
                for (int x = 0; x < w; x += 2)
                {
                    int rv = reference[(y * w + x) * 4 + 1];
                    same += Math.Abs(rv - readback[(y * w + x) * 4 + 1]);
                    flipped += Math.Abs(rv - readback[((h - 1 - y) * w + x) * 4 + 1]);
                }
            long total = Math.Max(1, same + flipped);
            if (Math.Abs(same - flipped) * 20 < total) return -1;
            return flipped < same ? 1 : 0;
        }
    }
}
