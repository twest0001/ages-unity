// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using UnityEditor;
using Debug = UnityEngine.Debug;

namespace Ages.Playtest.Editor
{
    /// <summary>Starts 2 to 4 local copies of a built game for co-op testing and stops only the copies it started.</summary>
    public static class PlaytestLauncher
    {
        static readonly List<Process> s_running = new List<Process>();

        public const string ExePref = "AgesPlaytest.LastExe";

        public static string[] ArgsFor(int copy, int copies, int port, string extra, string logFile, int screenW, int screenH)
        {
            var a = new List<string>
            {
                "-ages-playtest", "-ages-copy", copy.ToString(), "-ages-copies", copies.ToString(), "-ages-port", port.ToString(), "-ages-autostart",
                "-screen-fullscreen", "0", "-screen-width", screenW.ToString(), "-screen-height", screenH.ToString(),
            };
            if (!string.IsNullOrEmpty(logFile)) { a.Add("-logFile"); a.Add(logFile); }
            if (!string.IsNullOrWhiteSpace(extra)) a.AddRange(extra.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries));
            return a.ToArray();
        }

        /// <summary>Window size for a copy so that 2 sit side by side and 3 or 4 form a grid on a 1920 x 1080 display.</summary>
        public static (int w, int h) WindowSize(int copies) => copies <= 2 ? (960, 540) : (960, 520);

        public static List<Process> Launch(string exe, int copies, int port, string extra, string logFolder)
        {
            if (!File.Exists(exe)) throw new FileNotFoundException("The game program was not found: " + exe);
            copies = Math.Max(1, Math.Min(4, copies));
            StopAll();
            Directory.CreateDirectory(logFolder);
            var size = WindowSize(copies);
            for (int i = 1; i <= copies; i++)
            {
                var psi = new ProcessStartInfo(exe) { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(exe) };
                foreach (var a in ArgsFor(i, copies, port, extra, Path.Combine(logFolder, "copy" + i + ".log"), size.w, size.h)) psi.ArgumentList.Add(a);
                var p = Process.Start(psi);
                if (p != null) s_running.Add(p);
            }
            EditorPrefs.SetString(ExePref, exe);
            return s_running.ToList();
        }

        public static int RunningCount() { s_running.RemoveAll(p => { try { return p.HasExited; } catch (Exception) { return true; } }); return s_running.Count; }

        public static IReadOnlyList<Process> Running => s_running;

        /// <summary>Closes the copies this editor session started. Never touches any other process.</summary>
        public static void StopAll()
        {
            foreach (var p in s_running)
            {
                try { if (!p.HasExited) { p.CloseMainWindow(); if (!p.WaitForExit(1500)) p.Kill(); } }
                catch (Exception e) { Debug.LogWarning("[ages:playtest] could not stop copy: " + e.Message); }
            }
            s_running.Clear();
        }

        public static bool MultiplayerPlayModeInstalled() =>
            UnityEditor.PackageManager.PackageInfo.FindForPackageName("com.unity.multiplayer.playmode") != null;

        public static void OpenMultiplayerPlayMode() => EditorApplication.ExecuteMenuItem("Window/Multiplayer/Multiplayer Play Mode");

        public static void InstallMultiplayerPlayMode() => UnityEditor.PackageManager.Client.Add("com.unity.multiplayer.playmode");
    }

    /// <summary>Adds up the telemetry files of many testers: sessions, how long they played, where they quit, fails per job and fps.</summary>
    public static class TelemetryAggregate
    {
        public sealed class Summary
        {
            public int sessions;
            public float averageMinutes;
            public float averageFun;
            public int funAnswers;
            public float averageFps;
            public float worstLowFps;
            public readonly Dictionary<string, int> quitPlaces = new Dictionary<string, int>();
            public readonly Dictionary<string, JobStat> jobs = new Dictionary<string, JobStat>();
            public readonly List<string> builds = new List<string>();
        }

        public static Summary FromFolder(string folder, string buildFilter = null)
        {
            var s = new Summary();
            if (!Directory.Exists(folder)) return s;
            double minutes = 0, fun = 0, fps = 0; float low = float.MaxValue;
            foreach (var file in Directory.GetFiles(folder, "*.json", SearchOption.AllDirectories))
            {
                TelemetryData d;
                try { d = UnityEngine.JsonUtility.FromJson<TelemetryData>(File.ReadAllText(file)); } catch (Exception) { continue; }
                if (d == null || string.IsNullOrEmpty(d.sessionId) || d.schema == 0) continue;
                if (!string.IsNullOrEmpty(buildFilter) && d.buildId != buildFilter) continue;
                s.sessions++;
                minutes += d.lengthSeconds / 60.0;
                if (d.surveyFun > 0) { fun += d.surveyFun; s.funAnswers++; }
                if (d.fps.frames > 0) { fps += d.fps.avg; low = Math.Min(low, d.fps.low1); }
                string place = (string.IsNullOrEmpty(d.quitScene) ? "(unknown)" : d.quitScene) + (string.IsNullOrEmpty(d.quitCheckpoint) ? "" : " / " + d.quitCheckpoint);
                s.quitPlaces[place] = (s.quitPlaces.TryGetValue(place, out int n) ? n : 0) + 1;
                foreach (var j in d.jobs)
                {
                    if (!s.jobs.TryGetValue(j.job, out var t)) s.jobs[j.job] = t = new JobStat { job = j.job };
                    t.started += j.started; t.completed += j.completed; t.failed += j.failed; t.deaths += j.deaths; t.seconds += j.seconds;
                }
                if (!s.builds.Contains(d.buildId)) s.builds.Add(d.buildId);
            }
            if (s.sessions > 0)
            {
                s.averageMinutes = (float)(minutes / s.sessions);
                s.averageFps = (float)(fps / s.sessions);
                s.worstLowFps = low == float.MaxValue ? 0 : low;
            }
            if (s.funAnswers > 0) s.averageFun = (float)(fun / s.funAnswers);
            return s;
        }

        public static string Format(Summary s)
        {
            if (s.sessions == 0) return "No telemetry files found in that folder.";
            var sb = new System.Text.StringBuilder();
            sb.AppendLine($"{s.sessions} sessions, builds {string.Join(", ", s.builds)}");
            sb.AppendLine($"average length {s.averageMinutes:0.0} min, average fun {(s.funAnswers > 0 ? s.averageFun.ToString("0.0") + "/5 (" + s.funAnswers + " answers)" : "-")}");
            sb.AppendLine($"average fps {s.averageFps:0}, worst 1% low {s.worstLowFps:0}");
            sb.AppendLine();
            sb.AppendLine("Where players quit:");
            foreach (var kv in s.quitPlaces.OrderByDescending(k => k.Value).Take(8)) sb.AppendLine($"  {kv.Value,3}  {kv.Key}");
            sb.AppendLine();
            sb.AppendLine("Jobs (started / completed / failed / deaths):");
            foreach (var j in s.jobs.Values.OrderByDescending(x => x.failed + x.deaths).Take(12))
                sb.AppendLine($"  {j.job}: {j.started} / {j.completed} / {j.failed} / {j.deaths}");
            return sb.ToString();
        }
    }
}
