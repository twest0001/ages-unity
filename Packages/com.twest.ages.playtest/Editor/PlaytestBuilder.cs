// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace Ages.Playtest.Editor
{
    [Serializable]
    public sealed class PlaytestBuildSpec
    {
        public string outputRoot = "Builds/Playtest";
        public string gameName = "";
        public string buildId = "";
        public bool windows = true, linux = true;
        public bool development;
        public bool zip = true;
        public string endpointFile = "";     // empty = the user's config file
        public string steamAppId = "", steamDepotWindows = "", steamDepotLinux = "";
        public string playtestName = "";
        public bool hudOnStart;
        public bool recordClips = true;
        public bool surveyOnQuit = true;
        public bool feedbackButton = true;
        /// <summary>Scenes to build, separated by semicolons. Empty uses the scenes enabled in the build settings.</summary>
        public string scenes = "";
    }

    public sealed class PlaytestBuildResult
    {
        public bool ok;
        public string buildId;
        public string folder;
        public string error;
        public readonly List<string> files = new List<string>();
        public readonly List<string> notes = new List<string>();
    }

    /// <summary>
    /// Makes Windows and Linux playtest builds with a build id: the player, <c>ages-build.json</c>, an endpoint config that comes from the developer's own
    /// file (never from the project), a short README for testers, a zip (tar.gz for Linux) and a Steam Playtest upload folder.
    /// </summary>
    public static class PlaytestBuilder
    {
        public static string MakeBuildId(DateTime now, string commit, bool dirty) =>
            now.ToString("yyyyMMdd-HHmm") + (string.IsNullOrEmpty(commit) ? "" : "-" + commit) + (dirty ? "-dirty" : "");

        public static string GitCommit(out bool dirty)
        {
            dirty = false;
            try
            {
                string root = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
                string sha = Run("git", "rev-parse --short=7 HEAD", root)?.Trim();
                if (string.IsNullOrEmpty(sha) || sha.Length > 12) return "";
                dirty = !string.IsNullOrWhiteSpace(Run("git", "status --porcelain --untracked-files=no", root));
                return sha;
            }
            catch (Exception) { return ""; }
        }

        static string Run(string exe, string args, string cwd)
        {
            var psi = new ProcessStartInfo(exe, args) { WorkingDirectory = cwd, RedirectStandardOutput = true, RedirectStandardError = true, UseShellExecute = false, CreateNoWindow = true };
            using (var p = Process.Start(psi))
            {
                string o = p.StandardOutput.ReadToEnd();
                p.WaitForExit(15000);
                return p.ExitCode == 0 ? o : null;
            }
        }

        public static string DefaultGameName() => string.Concat(Application.productName.Where(c => char.IsLetterOrDigit(c) || c == '-' || c == '_'));

        public static bool TargetSupported(BuildTarget t) => BuildPipeline.IsBuildTargetSupported(BuildTargetGroup.Standalone, t);

        public static string TargetStatus(BuildTarget t) =>
            TargetSupported(t) ? "ready" : "the " + (t == BuildTarget.StandaloneWindows64 ? "Windows" : "Linux") + " build support module is not installed (Unity Hub > Installs > Add modules)";

        /// <summary>The text of ages-playtest.json for a build: the developer's endpoint plus the display options.</summary>
        public static string ConfigJson(PlaytestBuildSpec spec, PlaytestConfig endpoint)
        {
            var c = new PlaytestConfig
            {
                webhookUrl = endpoint.webhookUrl, endpointUrl = endpoint.endpointUrl, endpointToken = endpoint.endpointToken,
                maxUploadMiB = endpoint.maxUploadMiB > 0 ? endpoint.maxUploadMiB : 8f,
                showFeedbackButton = spec.feedbackButton, surveyOnQuit = spec.surveyOnQuit, hudOnStart = spec.hudOnStart,
                recordClips = spec.recordClips, playtestName = spec.playtestName, surveyMinSeconds = endpoint.surveyMinSeconds > 0 ? endpoint.surveyMinSeconds : 120f,
            };
            return JsonUtility.ToJson(c, true);
        }

        public static string BuildInfoJson(string buildId, string commit, string platform, string name) =>
            JsonUtility.ToJson(new PlaytestBuildInfo { buildId = buildId, commit = commit, platform = platform, name = name, builtUtc = DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ") }, true);

        public static string ReadmeText(PlaytestBuildSpec spec, string buildId, string target, bool hasEndpoint)
        {
            var sb = new StringBuilder();
            sb.AppendLine((string.IsNullOrEmpty(spec.playtestName) ? spec.gameName + " playtest" : spec.playtestName) + "  -  build " + buildId + " (" + target + ")");
            sb.AppendLine(new string('=', 60));
            sb.AppendLine();
            sb.AppendLine("Thank you for testing! This is an unfinished game: things will break, and that is exactly what we want to hear about.");
            sb.AppendLine();
            sb.AppendLine("HOW TO RUN");
            if (target == "windows") sb.AppendLine("  Unzip the folder anywhere and run " + spec.gameName + ".exe.");
            else sb.AppendLine("  Unpack the archive (tar -xzf), then run ./" + spec.gameName + ".x86_64  (if it will not start: chmod +x " + spec.gameName + ".x86_64).");
            sb.AppendLine();
            sb.AppendLine("KEYS");
            sb.AppendLine("  F7  send feedback (a short note, optional screenshot)");
            sb.AppendLine("  F8  bug report: saves a screenshot, the last log lines, where you are, your graphics settings and the last 30 seconds as a clip");
            if (spec.recordClips) sb.AppendLine("  F9  save a clip of the last 30 seconds (horizontal and vertical)");
            sb.AppendLine("  F3  show or hide the fps and memory display");
            sb.AppendLine();
            sb.AppendLine("WHAT IS SENT");
            sb.AppendLine("  Nothing is sent unless you press Send in a window. " + (hasEndpoint ? "Reports go to the developers." : "This build has no upload address: reports stay in the folder below, and you can send us that folder."));
            sb.AppendLine("  A report holds: your text, the build number, how long you played, the scene and position, graphics card, system memory and screen size,");
            sb.AppendLine("  the last log lines and a screenshot. User names and folders are removed from the log. No name, no account, no files from your PC.");
            sb.AppendLine("  On the first start the game asks if it may keep session numbers (play time, where you stop, fails per job, fps). Say no and nothing is recorded.");
            sb.AppendLine("  When you close the game it asks three questions (how fun, what was confusing, what made you laugh). You can skip them.");
            sb.AppendLine();
            sb.AppendLine("WHERE YOUR FILES ARE");
            sb.AppendLine("  Reports and session numbers are saved in the game's data folder, under AgesPlaytest:");
            sb.AppendLine(target == "windows" ? "  %USERPROFILE%\\AppData\\LocalLow\\<company>\\<game>\\AgesPlaytest" : "  ~/.config/unity3d/<company>/<game>/AgesPlaytest");
            sb.AppendLine("  Delete that folder to remove everything.");
            return sb.ToString();
        }

        public static string SteamAppBuildVdf(string appId, string buildId, string depotWindows, string depotLinux, string contentRoot)
        {
            var sb = new StringBuilder();
            sb.AppendLine("\"AppBuild\"");
            sb.AppendLine("{");
            sb.AppendLine("\t\"AppID\" \"" + (string.IsNullOrEmpty(appId) ? "YOUR_PLAYTEST_APP_ID" : appId) + "\"");
            sb.AppendLine("\t\"Desc\" \"" + buildId + "\"");
            sb.AppendLine("\t\"ContentRoot\" \"" + contentRoot.Replace('\\', '/') + "\"");
            sb.AppendLine("\t\"BuildOutput\" \"steam_output\"");
            sb.AppendLine("\t\"SetLive\" \"\"");
            sb.AppendLine("\t\"Depots\"");
            sb.AppendLine("\t{");
            if (depotWindows != null) sb.AppendLine("\t\t\"" + (string.IsNullOrEmpty(depotWindows) ? "YOUR_WINDOWS_DEPOT_ID" : depotWindows) + "\" \"depot_windows.vdf\"");
            if (depotLinux != null) sb.AppendLine("\t\t\"" + (string.IsNullOrEmpty(depotLinux) ? "YOUR_LINUX_DEPOT_ID" : depotLinux) + "\" \"depot_linux.vdf\"");
            sb.AppendLine("\t}");
            sb.AppendLine("}");
            return sb.ToString();
        }

        public static string SteamDepotVdf(string depotId, string localFolder)
        {
            return "\"DepotBuildConfig\"\n{\n\t\"DepotID\" \"" + depotId + "\"\n\t\"FileMapping\"\n\t{\n\t\t\"LocalPath\" \"" + localFolder.Replace('\\', '/') +
                   "/*\"\n\t\t\"DepotPath\" \".\"\n\t\t\"Recursive\" \"1\"\n\t}\n}\n";
        }

        static string SteamUploadScript(string appVdf) =>
            "#!/usr/bin/env bash\n# Uploads this folder to Steam. Needs steamcmd and your Steam account name in STEAM_USER; steamcmd asks for the password itself.\n" +
            "set -eu\ncd \"$(dirname \"$0\")\"\n: \"${STEAM_USER:?set STEAM_USER to your Steam account name}\"\nsteamcmd +login \"$STEAM_USER\" +run_app_build \"$PWD/" + appVdf + "\" +quit\n";

        /// <summary>Builds the selected targets. The editor is busy while Unity builds the players.</summary>
        public static PlaytestBuildResult Build(PlaytestBuildSpec spec)
        {
            var result = new PlaytestBuildResult();
            try
            {
                if (string.IsNullOrWhiteSpace(spec.gameName)) spec.gameName = DefaultGameName();
                string commit = GitCommit(out bool dirty);
                string id = !string.IsNullOrWhiteSpace(spec.buildId) ? spec.buildId : Environment.GetEnvironmentVariable("AGES_PLAYTEST_BUILD_ID");
                if (string.IsNullOrWhiteSpace(id)) id = MakeBuildId(DateTime.Now, commit, dirty);
                result.buildId = id;
                var scenes = !string.IsNullOrWhiteSpace(spec.scenes)
                    ? spec.scenes.Split(new[] { ';' }, StringSplitOptions.RemoveEmptyEntries)
                    : EditorBuildSettings.scenes.Where(s => s.enabled).Select(s => s.path).ToArray();
                if (scenes.Length == 0) { result.error = "No scenes are enabled in File > Build Profiles. Add the scenes the playtest needs."; return result; }

                string root = Path.GetFullPath(Path.IsPathRooted(spec.outputRoot) ? spec.outputRoot : Path.Combine(Application.dataPath, "..", spec.outputRoot));
                string folder = Path.Combine(root, id);
                result.folder = folder;
                Directory.CreateDirectory(folder);

                var endpoint = PlaytestEndpointFile.Load(string.IsNullOrWhiteSpace(spec.endpointFile) ? null : spec.endpointFile);
                if (!endpoint.HasEndpoint) result.notes.Add("No webhook or receiver is configured: this build saves reports on the tester's PC only.");

                var targets = new List<(BuildTarget target, string name, string ext)>();
                if (spec.windows) targets.Add((BuildTarget.StandaloneWindows64, "windows", ".exe"));
                if (spec.linux) targets.Add((BuildTarget.StandaloneLinux64, "linux", ".x86_64"));
                if (targets.Count == 0) { result.error = "No platform is selected."; return result; }

                var built = new List<(string platform, string dir)>();
                foreach (var t in targets)
                {
                    if (!TargetSupported(t.target)) { result.notes.Add(t.name + " skipped: " + TargetStatus(t.target)); continue; }
                    string dirName = spec.gameName + "-" + id + "-" + t.name;
                    string dir = Path.Combine(folder, dirName);
                    if (Directory.Exists(dir)) Directory.Delete(dir, true);
                    Directory.CreateDirectory(dir);
                    var report = BuildPipeline.BuildPlayer(new BuildPlayerOptions
                    {
                        scenes = scenes,
                        locationPathName = Path.Combine(dir, spec.gameName + t.ext),
                        target = t.target,
                        options = spec.development ? BuildOptions.Development : BuildOptions.None,
                    });
                    if (report.summary.result != UnityEditor.Build.Reporting.BuildResult.Succeeded)
                    {
                        result.error = t.name + " build failed (" + report.summary.result + ", " + report.summary.totalErrors + " errors). See the Console.";
                        return result;
                    }
                    string streaming = Path.Combine(dir, spec.gameName + "_Data", "StreamingAssets");
                    Directory.CreateDirectory(streaming);
                    File.WriteAllText(Path.Combine(streaming, PlaytestConfig.BuildFileName), BuildInfoJson(id, commit, t.name, spec.gameName));
                    File.WriteAllText(Path.Combine(streaming, PlaytestConfig.FileName), ConfigJson(spec, endpoint));
                    File.WriteAllText(Path.Combine(dir, "README-PLAYTEST.txt"), ReadmeText(spec, id, t.name, endpoint.HasEndpoint));
                    built.Add((t.name, dir));
                    result.files.Add(dir);
                }
                if (built.Count == 0) { result.error = "Nothing was built: " + string.Join("; ", result.notes); return result; }

                if (spec.zip)
                    foreach (var b in built)
                    {
                        string archive = Pack(b.dir, b.platform, result);
                        if (archive != null) result.files.Add(archive);
                    }

                string steam = Path.Combine(folder, "steam");
                Directory.CreateDirectory(steam);
                bool win = built.Any(b => b.platform == "windows"), lin = built.Any(b => b.platform == "linux");
                File.WriteAllText(Path.Combine(steam, "app_build.vdf"), SteamAppBuildVdf(spec.steamAppId, id, win ? spec.steamDepotWindows ?? "" : null, lin ? spec.steamDepotLinux ?? "" : null, ".."));
                foreach (var b in built)
                {
                    string depot = b.platform == "windows" ? spec.steamDepotWindows : spec.steamDepotLinux;
                    File.WriteAllText(Path.Combine(steam, "depot_" + b.platform + ".vdf"), SteamDepotVdf(string.IsNullOrEmpty(depot) ? "YOUR_" + b.platform.ToUpperInvariant() + "_DEPOT_ID" : depot, Path.GetFileName(b.dir)));
                }
                File.WriteAllText(Path.Combine(steam, "upload_steam.sh"), SteamUploadScript("app_build.vdf"));
                File.WriteAllText(Path.Combine(folder, "BUILD-NOTES.txt"),
                    "Build " + id + "\nBuilt " + DateTime.Now.ToString("yyyy-MM-dd HH:mm") + "\n\nSend testers the .zip (Windows) or .tar.gz (Linux).\nSteam Playtest: fill in the ids in steam/app_build.vdf and the depot files, then run steam/upload_steam.sh.\n");
                result.ok = true;
            }
            catch (Exception e) { result.error = e.Message; Debug.LogException(e); }
            return result;
        }

        static string Pack(string dir, string platform, PlaytestBuildResult result)
        {
            string parent = Path.GetDirectoryName(dir), name = Path.GetFileName(dir);
            if (platform == "linux")
            {
                string tar = Path.Combine(parent, name + ".tar.gz");
                try
                {
                    var psi = new ProcessStartInfo("tar", "-czf \"" + tar + "\" -C \"" + parent + "\" \"" + name + "\"") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true };
                    using (var p = Process.Start(psi)) { p.WaitForExit(600000); if (p.ExitCode == 0) return tar; }
                }
                catch (Exception) { /* no tar: fall through to zip */ }
                result.notes.Add("tar was not found, so the Linux build is a .zip: testers must run chmod +x on the program.");
            }
            string zip = Path.Combine(parent, name + ".zip");
            if (File.Exists(zip)) File.Delete(zip);
            ZipFile.CreateFromDirectory(dir, zip, System.IO.Compression.CompressionLevel.Optimal, true);
            return zip;
        }
    }

    /// <summary>Batch mode entry: <c>-executeMethod Ages.Playtest.Editor.PlaytestBuildCli.Build -playtestTargets windows,linux -playtestOut Builds/Playtest</c>.</summary>
    public static class PlaytestBuildCli
    {
        public static void Build()
        {
            var args = Environment.GetCommandLineArgs();
            string Arg(string name) { for (int i = 0; i < args.Length - 1; i++) if (args[i] == name) return args[i + 1]; return null; }
            var spec = new PlaytestBuildSpec();
            string targets = Arg("-playtestTargets") ?? "windows,linux";
            spec.windows = targets.Contains("windows"); spec.linux = targets.Contains("linux");
            spec.outputRoot = Arg("-playtestOut") ?? spec.outputRoot;
            spec.gameName = Arg("-playtestName") ?? "";
            spec.buildId = Arg("-playtestBuildId") ?? "";
            spec.endpointFile = Arg("-playtestConfig") ?? "";
            spec.playtestName = Arg("-playtestTitle") ?? "";
            spec.scenes = Arg("-playtestScenes") ?? "";
            spec.steamAppId = Arg("-steamApp") ?? ""; spec.steamDepotWindows = Arg("-steamDepotWindows") ?? ""; spec.steamDepotLinux = Arg("-steamDepotLinux") ?? "";
            spec.development = args.Contains("-playtestDevelopment");
            spec.zip = !args.Contains("-playtestNoZip");
            var r = PlaytestBuilder.Build(spec);
            foreach (var n in r.notes) Debug.Log("[ages:playtest] " + n);
            if (r.ok) { Debug.Log("AGES-PASS playtest.build " + r.buildId + " -> " + r.folder); EditorApplication.Exit(0); }
            else { Debug.LogError("AGES-FAIL playtest.build: " + r.error); EditorApplication.Exit(1); }
        }
    }
}
