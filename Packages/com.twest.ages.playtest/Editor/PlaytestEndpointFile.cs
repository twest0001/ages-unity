// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using UnityEngine;

namespace Ages.Playtest.Editor
{
    /// <summary>
    /// The endpoint settings of the developer: a webhook address and a receiver token. They live in a file in the user's own config folder, outside every project,
    /// so they can never be committed. Environment variables (AGES_PLAYTEST_WEBHOOK, AGES_PLAYTEST_ENDPOINT, AGES_PLAYTEST_TOKEN) win over the file.
    /// </summary>
    public static class PlaytestEndpointFile
    {
        public static string DefaultPath
        {
            get
            {
                string env = Environment.GetEnvironmentVariable("AGES_PLAYTEST_CONFIG");
                if (!string.IsNullOrWhiteSpace(env)) return env;
                string root = Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData); // %APPDATA% or ~/.config
                if (string.IsNullOrEmpty(root)) root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".config");
                return Path.Combine(root, "ages-playtest", "endpoint.json");
            }
        }

        public static PlaytestConfig Load(string path = null)
        {
            var cfg = new PlaytestConfig();
            path = path ?? DefaultPath;
            if (File.Exists(path)) JsonUtility.FromJsonOverwrite(File.ReadAllText(path), cfg);
            string v;
            if (!string.IsNullOrWhiteSpace(v = Environment.GetEnvironmentVariable("AGES_PLAYTEST_WEBHOOK"))) cfg.webhookUrl = v.Trim();
            if (!string.IsNullOrWhiteSpace(v = Environment.GetEnvironmentVariable("AGES_PLAYTEST_ENDPOINT"))) cfg.endpointUrl = v.Trim();
            if (!string.IsNullOrWhiteSpace(v = Environment.GetEnvironmentVariable("AGES_PLAYTEST_TOKEN"))) cfg.endpointToken = v.Trim();
            return cfg;
        }

        public static void Save(PlaytestConfig cfg, string path = null)
        {
            path = path ?? DefaultPath;
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            File.WriteAllText(path, JsonUtility.ToJson(cfg, true));
            try
            {
                if (Application.platform != RuntimePlatform.WindowsEditor)
                    new System.Diagnostics.Process { StartInfo = { FileName = "chmod", Arguments = "600 \"" + path + "\"", UseShellExecute = false, CreateNoWindow = true } }.Start();
            }
            catch (Exception) { /* permissions are a courtesy */ }
        }

        /// <summary>True when the file is inside the project folder, where a commit could pick it up.</summary>
        public static bool InsideProject(string path)
        {
            string project = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
            return Path.GetFullPath(path).StartsWith(project + Path.DirectorySeparatorChar, StringComparison.Ordinal);
        }
    }
}
