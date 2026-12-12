// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using UnityEngine;

namespace Ages.Playtest
{
    /// <summary>
    /// Where reports go and what the kit shows. It is read from a file that is never part of the repository: <c>ages-playtest.json</c> in the build's
    /// StreamingAssets folder (the build script writes it), next to the game, or in the user's data folder, and from environment variables
    /// (<c>AGES_PLAYTEST_WEBHOOK</c>, <c>AGES_PLAYTEST_ENDPOINT</c>, <c>AGES_PLAYTEST_TOKEN</c>), which win over the file.
    /// </summary>
    [Serializable]
    public sealed class PlaytestConfig
    {
        [Tooltip("Discord webhook address that receives reports. Keep it out of the repository: it comes from the build script.")]
        public string webhookUrl = "";

        [Tooltip("Address of a self-hosted receiver (the script in Tools~/receiver). Used when no webhook is set, or in addition to it.")]
        public string endpointUrl = "";

        [Tooltip("Bearer token the self-hosted receiver expects.")]
        public string endpointToken = "";

        [Tooltip("Largest upload in MiB. A clip that would not fit stays on the tester's disk and the report says so.")]
        public float maxUploadMiB = 8f;

        [Tooltip("Show the small Feedback button in the corner of the screen.")]
        public bool showFeedbackButton = true;

        [Tooltip("Ask the 3 question survey when the game is closed.")]
        public bool surveyOnQuit = true;

        [Tooltip("Do not ask the survey for sessions shorter than this many seconds.")]
        public float surveyMinSeconds = 120f;

        [Tooltip("Show the fps and memory HUD when the game starts (F3 toggles it).")]
        public bool hudOnStart;

        [Tooltip("Keep the last 30 seconds in memory so a bug report can include a clip. Needs AGES Clips; costs under 1 ms per frame.")]
        public bool recordClips = true;

        [Tooltip("A name for the playtest, shown in the feedback window (for example Storm Crew playtest 3).")]
        public string playtestName = "";

        public bool HasEndpoint => !string.IsNullOrWhiteSpace(webhookUrl) || !string.IsNullOrWhiteSpace(endpointUrl);

        public const string FileName = "ages-playtest.json";
        public const string BuildFileName = "ages-build.json";

        static PlaytestConfig s_current;

        public static PlaytestConfig Current => s_current ?? (s_current = Load());

        public static void Reload() => s_current = null;

        /// <summary>The folders searched for the config file, first match wins.</summary>
        public static string[] SearchPaths()
        {
            string env = Environment.GetEnvironmentVariable("AGES_PLAYTEST_CONFIG");
            return new[]
            {
                string.IsNullOrWhiteSpace(env) ? null : env,
                Path.Combine(Application.streamingAssetsPath, FileName),
                Path.GetFullPath(Path.Combine(Application.dataPath, "..", FileName)),
                Path.Combine(Application.persistentDataPath, FileName),
            };
        }

        public static bool FileExists()
        {
            foreach (var p in SearchPaths()) if (p != null && File.Exists(p)) return true;
            return false;
        }

        static PlaytestConfig Load()
        {
            var cfg = new PlaytestConfig();
            foreach (var p in SearchPaths())
            {
                if (p == null || !File.Exists(p)) continue;
                try { JsonUtility.FromJsonOverwrite(File.ReadAllText(p), cfg); break; }
                catch (Exception e) { Debug.LogWarning("[ages:playtest] cannot read " + p + ": " + e.Message); }
            }
            string v;
            if (!string.IsNullOrWhiteSpace(v = Environment.GetEnvironmentVariable("AGES_PLAYTEST_WEBHOOK"))) cfg.webhookUrl = v.Trim();
            if (!string.IsNullOrWhiteSpace(v = Environment.GetEnvironmentVariable("AGES_PLAYTEST_ENDPOINT"))) cfg.endpointUrl = v.Trim();
            if (!string.IsNullOrWhiteSpace(v = Environment.GetEnvironmentVariable("AGES_PLAYTEST_TOKEN"))) cfg.endpointToken = v.Trim();
            return cfg;
        }

        public static PlaytestConfig ForTests(PlaytestConfig c) { s_current = c; return c; }
    }

    /// <summary>The build id and version of this build. The build script writes <c>ages-build.json</c> into StreamingAssets; the editor reports "editor".</summary>
    [Serializable]
    public sealed class PlaytestBuildInfo
    {
        public string buildId = "";
        public string builtUtc = "";
        public string commit = "";
        public string platform = "";
        public string name = "";

        static PlaytestBuildInfo s_current;

        public static PlaytestBuildInfo Current => s_current ?? (s_current = Load());

        public static string Id => Current.buildId;

        static PlaytestBuildInfo Load()
        {
            var info = new PlaytestBuildInfo();
            try
            {
                string path = Path.Combine(Application.streamingAssetsPath, PlaytestConfig.BuildFileName);
                if (File.Exists(path)) JsonUtility.FromJsonOverwrite(File.ReadAllText(path), info);
            }
            catch (Exception) { /* no build file: fall through */ }
            if (string.IsNullOrEmpty(info.buildId)) info.buildId = Application.isEditor ? "editor" : "unknown-" + Application.version;
            if (string.IsNullOrEmpty(info.platform)) info.platform = Application.platform.ToString();
            return info;
        }

        public static void ForTests(PlaytestBuildInfo i) => s_current = i;
    }

    /// <summary>Folders the kit writes to. Each local copy of a game (see <see cref="PlaytestInstance"/>) gets its own, so copies do not mix their files.</summary>
    public static class PlaytestPaths
    {
        public static string DataRoot
        {
            get
            {
                string suffix = PlaytestInstance.Count > 1 ? "-copy" + PlaytestInstance.Index : "";
                return Path.Combine(Application.persistentDataPath, "AgesPlaytest" + suffix);
            }
        }

        public static string Reports => Path.Combine(DataRoot, "reports");
        public static string Telemetry => Path.Combine(DataRoot, "telemetry");
    }
}
