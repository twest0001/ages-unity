// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Playtest
{
    [Serializable] public sealed class KeyValueText { public string key; public string value; }

    [Serializable]
    public sealed class MachineSettings
    {
        public string qualityLevel, resolution, fullscreen, graphicsApi, gpu, cpu, os, unityVersion, appVersion, language;
        public int vSync, targetFrameRate, cpuCores, systemMemoryMiB, gpuMemoryMiB;

        public static MachineSettings Capture()
        {
            var s = new MachineSettings
            {
                qualityLevel = QualitySettings.names.Length > 0 ? QualitySettings.names[QualitySettings.GetQualityLevel()] : "",
                resolution = Screen.width + "x" + Screen.height,
                fullscreen = Screen.fullScreenMode.ToString(),
                vSync = QualitySettings.vSyncCount,
                targetFrameRate = Application.targetFrameRate,
                graphicsApi = SystemInfo.graphicsDeviceType.ToString(),
                gpu = SystemInfo.graphicsDeviceName,
                gpuMemoryMiB = SystemInfo.graphicsMemorySize,
                cpu = SystemInfo.processorType,
                cpuCores = SystemInfo.processorCount,
                systemMemoryMiB = SystemInfo.systemMemorySize,
                os = SystemInfo.operatingSystemFamily + " " + OsVersion(),
                unityVersion = Application.unityVersion,
                appVersion = Application.version,
                language = Application.systemLanguage.ToString(),
            };
            return s;
        }

        // SystemInfo.operatingSystem can carry the kernel build line, which names the machine on some systems: keep the version only.
        static string OsVersion()
        {
            string os = SystemInfo.operatingSystem ?? "";
            int cut = os.IndexOf(" #", StringComparison.Ordinal);
            if (cut > 0) os = os.Substring(0, cut);
            return Redactor.Scrub(os);
        }
    }

    /// <summary>One report: a bug report, a piece of feedback, a survey or a session summary. It is saved as report.json beside the other files of the report.</summary>
    [Serializable]
    public sealed class PlaytestReport
    {
        public int schema = 1;
        public string kind = "bug";           // bug, feedback, survey, session
        public string category = "";          // feedback: bug, idea, praise, other
        public string text = "";              // what the tester typed
        public string buildId, playtestName, sessionId, createdUtc;
        public int copy = 1, copies = 1;
        public string scene = "", position = "", cameraPosition = "", checkpoint = "", job = "";
        public List<string> loadedScenes = new List<string>();
        public float sessionSeconds;
        public FpsSummary fps;
        public float recentFps, recentLowFps, memoryMiB, managedMiB;
        public MachineSettings settings;
        public List<KeyValueText> extra = new List<KeyValueText>();
        public int surveyFun;                 // 1 to 5, 0 = none
        public string surveyConfusing = "", surveyLaugh = "";
        public List<string> files = new List<string>();
        public List<string> notes = new List<string>();

        public const string FileName = "report.json";
    }

    /// <summary>Creates the folder of a report and writes its files.</summary>
    public static class ReportFolder
    {
        public static string Create(string kind, string buildId)
        {
            string name = Sanitize(buildId) + "_" + DateTime.Now.ToString("yyyyMMdd-HHmmss") + "_" + kind;
            string dir = Path.Combine(PlaytestPaths.Reports, name);
            int n = 1;
            while (Directory.Exists(dir)) dir = Path.Combine(PlaytestPaths.Reports, name + "_" + (++n));
            Directory.CreateDirectory(dir);
            return dir;
        }

        public static string Sanitize(string s)
        {
            if (string.IsNullOrEmpty(s)) return "build";
            var sb = new StringBuilder();
            foreach (char c in s) sb.Append(char.IsLetterOrDigit(c) || c == '-' || c == '.' ? c : '_');
            return sb.ToString();
        }

        public static void Write(string dir, PlaytestReport r)
        {
            File.WriteAllText(Path.Combine(dir, PlaytestReport.FileName), JsonUtility.ToJson(r, true), new UTF8Encoding(false));
        }

        public static PlaytestReport Read(string dir)
        {
            string p = Path.Combine(dir, PlaytestReport.FileName);
            return File.Exists(p) ? JsonUtility.FromJson<PlaytestReport>(File.ReadAllText(p)) : null;
        }

        public const string SentMarker = "sent.json";

        public static bool IsSent(string dir) => File.Exists(Path.Combine(dir, SentMarker));

        public static void MarkSent(string dir, string sink) =>
            File.WriteAllText(Path.Combine(dir, SentMarker), "{\"sink\":\"" + sink + "\",\"utc\":\"" + DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ") + "\"}");

        /// <summary>Reports that were saved but never uploaded, newest first.</summary>
        public static List<string> Unsent()
        {
            var list = new List<string>();
            if (!Directory.Exists(PlaytestPaths.Reports)) return list;
            foreach (var d in Directory.GetDirectories(PlaytestPaths.Reports))
                if (!IsSent(d) && File.Exists(Path.Combine(d, PlaytestReport.FileName))) list.Add(d);
            list.Sort((a, b) => string.CompareOrdinal(b, a));
            return list;
        }
    }
}
