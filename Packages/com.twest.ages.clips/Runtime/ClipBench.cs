// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.IO;
using System.Linq;
using UnityEngine;

namespace Ages.Clips
{
    /// <summary>
    /// A self-check for built players: start the game with <c>-ages-clips-bench</c> and it measures the frame time with and without the
    /// recorder, plays a tone, saves a clip, checks the file and quits with exit code 0 (pass) or 1 (fail). The result lines start with
    /// <c>AGES-INFO clips.bench</c>, <c>AGES-PASS clips.bench</c> or <c>AGES-FAIL clips.bench</c>.
    /// </summary>
    internal sealed class ClipBench : MonoBehaviour
    {
        public static bool Requested => Environment.GetCommandLineArgs().Contains("-ages-clips-bench");

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.AfterSceneLoad)]
        static void Boot()
        {
            if (!Requested) return;
            var go = new GameObject("AGES Clips Bench");
            DontDestroyOnLoad(go);
            go.AddComponent<ClipBench>();
        }

        IEnumerator Start()
        {
            QualitySettings.vSyncCount = 0;
            Application.targetFrameRate = -1;
            var rec = ClipRecorder.Instance;
            if (rec == null)
            {
                var rgo = new GameObject("AGES Clip Recorder");
                DontDestroyOnLoad(rgo);
                rec = rgo.AddComponent<ClipRecorder>();
                rec.settings.recordOnStart = false;
            }
            yield return null;
            rec.StopRecording();
            yield return new WaitForSecondsRealtime(2f);
            float off = 0f; int offN = 0;
            yield return Measure(5f, (ms, n) => { off = ms; offN = n; });

            var listener = FindFirstObjectByType<AudioListener>();
            if (listener == null)
            {
                var cam = Camera.main != null ? Camera.main.gameObject : new GameObject("AGES Bench Listener");
                listener = cam.AddComponent<AudioListener>();
            }
            var src = listener.gameObject.AddComponent<AudioSource>();
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("AGES_CLIPS_BENCH_NOTONE")))
            {
                src.clip = Tone();
                src.loop = true;
                src.volume = 0.2f;
                src.Play();
            }

            rec.StartRecording();
            yield return new WaitForSecondsRealtime(3f);
            float on = 0f; int onN = 0;
            yield return Measure(8f, (ms, n) => { on = ms; onN = n; });

            var job = rec.SaveClip("bench");
            float waited = 0f;
            while (job.State == ClipJobState.Running && waited < 120f) { waited += Time.unscaledDeltaTime; yield return null; }

            string audioNote = "none";
            bool audioOk = false, fileOk = false;
            if (job.State == ClipJobState.Done && job.Primary != null && File.Exists(job.Primary))
            {
                fileOk = new FileInfo(job.Primary).Length > 1000;
                audioOk = job.Files.Any(f => f.EndsWith(".wav")) || (job.Primary.EndsWith(".mp4") && Contains(job.Primary, "mp4a"));
                audioNote = audioOk ? "yes" : "no";
            }
            float delta = on - off;
            Debug.Log($"AGES-INFO clips.bench screen={Screen.width}x{Screen.height} capture={rec.CaptureWidth}x{rec.CaptureHeight} frameMsOff={off:0.000} frameMsOn={on:0.000} deltaMs={delta:0.000} " +
                      $"fpsOff={1000f / Mathf.Max(0.001f, off):0} fpsOn={1000f / Mathf.Max(0.001f, on):0} mainThreadMs={rec.MainThreadMs:0.000} encodeMs={rec.EncodeMs:0.0} " +
                      $"dropped={rec.DroppedFrames} buffered={rec.Ring.Count} audio={audioNote} clip={job.Primary} seconds={job.Seconds:0.0} frames={offN}/{onN}");
            bool ok = job.State == ClipJobState.Done && fileOk && audioOk && rec.Ring.Count > 20;
            Debug.Log((ok ? "AGES-PASS" : "AGES-FAIL") + " clips.bench " + (job.State == ClipJobState.Done ? "" : "job: " + job.Error));
            src.Stop();
            rec.StopRecording();
            QualitySettings.vSyncCount = 1;
            Application.targetFrameRate = 60;
            yield return new WaitForSecondsRealtime(1.5f);
            UnityEngine.Rendering.AsyncGPUReadback.WaitAllRequests();
            // Some Linux drivers can hang while a window that was rendering thousands of frames per second shuts down.
            // This is a self-check, so if the normal exit has not finished in 15 s, end the process with the same exit code.
            int code = ok ? 0 : 1;
            var watchdog = new System.Threading.Thread(() =>
            {
                System.Threading.Thread.Sleep(15000);
                try { System.Diagnostics.Process.GetCurrentProcess().Kill(); } catch { Environment.Exit(code); }
            }) { IsBackground = true };
            watchdog.Start();
            Application.Quit(code);
        }

        static IEnumerator Measure(float seconds, Action<float, int> done)
        {
            double t = 0; int n = 0;
            while (t < seconds)
            {
                yield return null;
                t += Time.unscaledDeltaTime;
                n++;
            }
            done((float)(t * 1000.0 / Mathf.Max(1, n)), n);
        }

        static AudioClip Tone()
        {
            int rate = 44100;
            var data = new float[rate * 2];
            for (int i = 0; i < data.Length; i++) data[i] = Mathf.Sin(2f * Mathf.PI * 440f * i / rate) * 0.5f;
            var c = AudioClip.Create("tone", data.Length, 1, rate, false);
            c.SetData(data, 0);
            return c;
        }

        static bool Contains(string path, string ascii)
        {
            var bytes = File.ReadAllBytes(path);
            var pat = System.Text.Encoding.ASCII.GetBytes(ascii);
            for (int i = 0; i <= bytes.Length - pat.Length; i++)
            {
                int j = 0;
                while (j < pat.Length && bytes[i + j] == pat[j]) j++;
                if (j == pat.Length) return true;
            }
            return false;
        }
    }
}
