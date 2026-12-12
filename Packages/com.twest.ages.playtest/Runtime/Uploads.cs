// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnityEngine;
using UnityEngine.Networking;

namespace Ages.Playtest
{
    public sealed class UploadResult
    {
        public bool ok;
        public string sink = "";
        public string message = "";
        public List<string> sent = new List<string>();
        public List<string> skipped = new List<string>();
    }

    /// <summary>Builds the messages that go to a Discord webhook. Pure functions, so they are tested without a network.</summary>
    public static class DiscordPayload
    {
        public static string Escape(string s)
        {
            if (s == null) return "";
            var sb = new StringBuilder(s.Length + 8);
            foreach (char c in s)
            {
                switch (c)
                {
                    case '"': sb.Append("\\\""); break;
                    case '\\': sb.Append("\\\\"); break;
                    case '\n': sb.Append("\\n"); break;
                    case '\r': break;
                    case '\t': sb.Append(' '); break;
                    default: if (c < 0x20) sb.Append(' '); else sb.Append(c); break;
                }
            }
            return sb.ToString();
        }

        static string Cut(string s, int max)
        {
            s = s ?? "";
            return s.Length <= max ? s : s.Substring(0, Math.Max(0, max - 1)) + "…";
        }

        static void Field(StringBuilder sb, ref bool first, string name, string value, bool inline = true)
        {
            if (string.IsNullOrWhiteSpace(value)) return;
            if (!first) sb.Append(',');
            first = false;
            sb.Append("{\"name\":\"").Append(Escape(Cut(name, 250))).Append("\",\"value\":\"").Append(Escape(Cut(value, 1000))).Append("\",\"inline\":").Append(inline ? "true" : "false").Append('}');
        }

        public static string Title(PlaytestReport r)
        {
            switch (r.kind)
            {
                case "bug": return "Bug report";
                case "feedback": return "Feedback" + (string.IsNullOrEmpty(r.category) ? "" : " (" + r.category + ")");
                case "survey": return "Survey: fun " + r.surveyFun + "/5";
                default: return "Session summary";
            }
        }

        static int Color(string kind) => kind == "bug" ? 0xD9534F : kind == "feedback" ? 0x5BC0DE : kind == "survey" ? 0x5CB85C : 0x999999;

        /// <summary>The payload_json of a webhook message. Mentions are switched off so typed text cannot ping anyone.</summary>
        public static string Build(PlaytestReport r, IList<string> attached, IList<string> skipped)
        {
            var sb = new StringBuilder();
            sb.Append("{\"username\":\"AGES Playtest\",\"allowed_mentions\":{\"parse\":[]},\"embeds\":[{");
            sb.Append("\"title\":\"").Append(Escape(Title(r))).Append("\",");
            string desc = r.text ?? "";
            if (r.kind == "survey")
                desc = "**What was confusing?** " + (string.IsNullOrWhiteSpace(r.surveyConfusing) ? "-" : r.surveyConfusing) + "\n**What made you laugh?** " + (string.IsNullOrWhiteSpace(r.surveyLaugh) ? "-" : r.surveyLaugh);
            sb.Append("\"description\":\"").Append(Escape(Cut(desc, 1800))).Append("\",");
            sb.Append("\"color\":").Append(Color(r.kind)).Append(',');
            sb.Append("\"fields\":[");
            bool first = true;
            Field(sb, ref first, "Build", r.buildId);
            Field(sb, ref first, "Session", r.sessionId + (r.copies > 1 ? " (copy " + r.copy + "/" + r.copies + ")" : ""));
            Field(sb, ref first, "Length", FormatLength(r.sessionSeconds));
            Field(sb, ref first, "Scene", r.scene);
            Field(sb, ref first, "Job / checkpoint", string.Join(" / ", new[] { r.job, r.checkpoint }.Where(x => !string.IsNullOrEmpty(x))));
            Field(sb, ref first, "Position", r.position);
            if (r.fps.frames > 0) Field(sb, ref first, "Fps", "avg " + r.fps.avg.ToString("0") + ", 1% low " + r.fps.low1.ToString("0") + ", min " + r.fps.min.ToString("0"));
            if (r.memoryMiB > 0) Field(sb, ref first, "Memory", r.memoryMiB.ToString("0") + " MiB");
            if (r.settings != null) Field(sb, ref first, "Machine", Cut(r.settings.gpu, 60) + ", " + r.settings.os + ", " + r.settings.resolution + ", " + r.settings.qualityLevel, false);
            foreach (var kv in r.extra.Take(6)) Field(sb, ref first, kv.key, kv.value);
            if (attached != null && attached.Count > 0) Field(sb, ref first, "Files", string.Join(", ", attached), false);
            if (skipped != null && skipped.Count > 0) Field(sb, ref first, "Not uploaded", string.Join(", ", skipped), false);
            sb.Append("],\"footer\":{\"text\":\"").Append(Escape(string.IsNullOrEmpty(r.playtestName) ? "AGES Playtest Kit" : r.playtestName)).Append("\"}}]}");
            return sb.ToString();
        }

        public static string FormatLength(float seconds)
        {
            if (seconds <= 0) return "";
            int s = (int)seconds;
            return s >= 3600 ? $"{s / 3600}h {s % 3600 / 60}m" : s >= 60 ? $"{s / 60}m {s % 60}s" : s + "s";
        }
    }

    /// <summary>Sends a saved report folder to the configured sinks (Discord webhook, self-hosted receiver).</summary>
    public static class ReportUploader
    {
        static readonly string[] s_priority = { "report.json", "screenshot.png", "log.txt", "telemetry.json" };

        /// <summary>The files of a report folder in the order they are uploaded, within the size limit. The rest are named in skipped.</summary>
        public static List<string> Choose(string dir, float maxMiB, List<string> skipped)
        {
            long budget = (long)(maxMiB * 1024 * 1024);
            var all = Directory.GetFiles(dir).Where(f => Path.GetFileName(f) != ReportFolder.SentMarker).ToList();
            all.Sort((a, b) =>
            {
                int pa = Array.IndexOf(s_priority, Path.GetFileName(a)), pb = Array.IndexOf(s_priority, Path.GetFileName(b));
                if (pa < 0) pa = 100; if (pb < 0) pb = 100;
                return pa != pb ? pa.CompareTo(pb) : new FileInfo(a).Length.CompareTo(new FileInfo(b).Length);
            });
            var chosen = new List<string>();
            foreach (var f in all)
            {
                long len = new FileInfo(f).Length;
                if (chosen.Count >= 9 || len > budget) { skipped.Add(Path.GetFileName(f) + " (" + (len / 1048576f).ToString("0.0") + " MiB)"); continue; }
                budget -= len;
                chosen.Add(f);
            }
            return chosen;
        }

        static string Mime(string file)
        {
            switch (Path.GetExtension(file).ToLowerInvariant())
            {
                case ".png": return "image/png";
                case ".json": return "application/json";
                case ".txt": case ".log": return "text/plain";
                case ".mp4": return "video/mp4";
                case ".avi": return "video/x-msvideo";
                default: return "application/octet-stream";
            }
        }

        /// <summary>Coroutine: uploads one report folder. The result says what was sent; nothing is ever logged with the address in it.</summary>
        public static IEnumerator Send(string dir, PlaytestConfig cfg, Action<UploadResult> done)
        {
            var result = new UploadResult();
            var report = ReportFolder.Read(dir);
            if (report == null) { result.message = "no report.json"; done?.Invoke(result); yield break; }
            if (!cfg.HasEndpoint) { result.message = "no endpoint is configured"; done?.Invoke(result); yield break; }

            var skipped = new List<string>();
            var files = Choose(dir, cfg.maxUploadMiB, skipped);
            bool ok = true;
            string message = "";

            if (!string.IsNullOrWhiteSpace(cfg.webhookUrl))
            {
                var form = new List<IMultipartFormSection>();
                var names = files.Select(Path.GetFileName).ToList();
                form.Add(new MultipartFormDataSection("payload_json", DiscordPayload.Build(report, names, skipped), Encoding.UTF8, "application/json"));
                for (int i = 0; i < files.Count; i++)
                    form.Add(new MultipartFormFileSection("files[" + i + "]", File.ReadAllBytes(files[i]), Path.GetFileName(files[i]), Mime(files[i])));
                string url = cfg.webhookUrl.Contains("?") ? cfg.webhookUrl : cfg.webhookUrl + "?wait=true";
                using (var req = UnityWebRequest.Post(url, form))
                {
                    req.timeout = 60;
                    yield return req.SendWebRequest();
                    bool good = req.result == UnityWebRequest.Result.Success;
                    if (good) { result.sink += "discord "; result.sent.AddRange(names); }
                    else { ok = false; message = "Discord: " + Redactor.Scrub(req.error) + (req.responseCode == 429 ? " (rate limited, will retry later)" : ""); }
                }
            }

            if (!string.IsNullOrWhiteSpace(cfg.endpointUrl))
            {
                var form = new List<IMultipartFormSection>();
                form.Add(new MultipartFormDataSection("report", File.ReadAllText(Path.Combine(dir, PlaytestReport.FileName)), Encoding.UTF8, "application/json"));
                foreach (var f in files) form.Add(new MultipartFormFileSection("files", File.ReadAllBytes(f), Path.GetFileName(f), Mime(f)));
                using (var req = UnityWebRequest.Post(cfg.endpointUrl.TrimEnd('/') + "/report", form))
                {
                    req.timeout = 60;
                    if (!string.IsNullOrWhiteSpace(cfg.endpointToken)) req.SetRequestHeader("Authorization", "Bearer " + cfg.endpointToken);
                    yield return req.SendWebRequest();
                    bool good = req.result == UnityWebRequest.Result.Success;
                    if (good) { result.sink += "receiver "; foreach (var f in files) result.sent.Add(Path.GetFileName(f)); }
                    else { ok = false; message += (message.Length > 0 ? "; " : "") + "Receiver: " + Redactor.Scrub(req.error); }
                }
            }

            result.ok = ok;
            result.sink = result.sink.Trim();
            result.skipped = skipped;
            result.message = ok ? "Sent" + (skipped.Count > 0 ? " (kept on this PC: " + string.Join(", ", skipped) + ")" : "") : message;
            if (ok) ReportFolder.MarkSent(dir, result.sink);
            done?.Invoke(result);
        }
    }
}
