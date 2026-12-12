// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Ages.Clips
{
    public enum ClipJobState { Running, Done, Failed }

    /// <summary>What to save: the frames, the name and the caption.</summary>
    public sealed class ClipRequest
    {
        public ClipFrame[] horizontal;
        public ClipFrame[] vertical;
        /// <summary>File path without extension; "_h" and "_v" are added when both orientations are saved.</summary>
        public string basePath;
        public string caption;
        public string ffmpegPath;
        public int crf = 23;
        public string info = "";
        /// <summary>Gives the sound that matches frames recorded between two times (called on the export thread). Null: no sound.</summary>
        public Func<double, double, AudioSlice> audio;
        public int audioKbps = 128;
    }

    /// <summary>A save in progress (or finished). Files lists everything written.</summary>
    public sealed class ClipJob
    {
        public ClipJobState State { get; internal set; } = ClipJobState.Running;
        public readonly List<string> Files = new List<string>();
        public string Error;
        public string Note;
        public double Seconds;
        public bool UsedFfmpeg;
        public string Caption;
        public bool Reported;
        public Task Task;
        public string Primary => Files.FirstOrDefault(f => f.EndsWith(".mp4") && f.Contains("_h")) ?? Files.FirstOrDefault(f => f.EndsWith(".mp4") || f.EndsWith(".avi"));
        public void Wait(int ms = 120000) => Task?.Wait(ms);
    }

    /// <summary>Turns buffered frames into files: an MJPEG .avi first, then MP4 through ffmpeg when it is available.</summary>
    public static class ClipExporter
    {
        public static ClipJob Start(ClipRequest r)
        {
            var job = new ClipJob { Caption = r.caption };
            job.Task = Task.Run(() => Run(r, job));
            return job;
        }

        static void Run(ClipRequest r, ClipJob job)
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(r.basePath) ?? ".");
                string ffmpeg = FfmpegLocator.Resolve(r.ffmpegPath);
                bool both = r.horizontal != null && r.horizontal.Length > 0 && r.vertical != null && r.vertical.Length > 0;
                if (r.horizontal != null && r.horizontal.Length > 0)
                    One(r, job, r.horizontal, false, r.basePath + (both ? "_h" : ""), ffmpeg);
                if (r.vertical != null && r.vertical.Length > 0)
                    One(r, job, r.vertical, true, r.basePath + (both ? "_v" : "_vertical"), ffmpeg);
                if (job.Files.Count == 0) throw new InvalidOperationException("The buffer is empty: nothing to save yet.");
                string json = r.basePath + ".json";
                File.WriteAllText(json, "{\n  \"caption\": " + Json(r.caption) + ",\n  \"files\": [" + string.Join(", ", job.Files.Select(f => Json(Path.GetFileName(f)))) +
                                        "],\n  \"seconds\": " + job.Seconds.ToString("0.0", System.Globalization.CultureInfo.InvariantCulture) + ",\n  \"mp4\": " + (job.UsedFfmpeg ? "true" : "false") +
                                        ",\n  \"info\": " + Json(r.info) + "\n}\n");
                job.Files.Add(json);
                job.State = ClipJobState.Done;
            }
            catch (Exception e)
            {
                job.Error = e.Message;
                job.State = ClipJobState.Failed;
            }
        }

        static void One(ClipRequest r, ClipJob job, ClipFrame[] frames, bool vertical, string stem, string ffmpeg)
        {
            var jpegs = frames.Select(f => vertical ? f.vertical : f.full).ToArray();
            int w = vertical ? frames[0].vertWidth : frames[0].width, h = frames[0].height;
            double span = frames[frames.Length - 1].time - frames[0].time;
            job.Seconds = Math.Max(job.Seconds, span);
            int fps1000 = frames.Length > 1 && span > 0.01 ? (int)Math.Round((frames.Length - 1) / span * 1000.0) : 24000;
            fps1000 = Math.Max(1000, Math.Min(120000, fps1000));
            string avi = stem + ".avi";
            MjpegAvi.Write(avi, jpegs, w, h, fps1000);

            string caption = r.caption?.Trim();
            string wav = null;
            var sound = r.audio?.Invoke(frames[0].time, frames[frames.Length - 1].time);
            if (sound != null && sound.pcm.Length > 0) { wav = stem + ".wav"; WavFile.Write(wav, sound); }
            if (ffmpeg != null)
            {
                string mp4 = stem + ".mp4";
                string err = Transcode(ffmpeg, avi, wav, mp4, caption, w, h, vertical, r.crf, r.audioKbps, out bool captionDropped);
                if (err == null)
                {
                    File.Delete(avi);
                    if (wav != null) File.Delete(wav);
                    job.Files.Add(mp4);
                    job.UsedFfmpeg = true;
                    if (captionDropped) job.Note = "The caption could not be drawn (this ffmpeg has no drawtext); it is saved next to the clip.";
                    if (captionDropped && !string.IsNullOrEmpty(caption)) File.WriteAllText(stem + ".txt", caption);
                    if (captionDropped && File.Exists(stem + ".txt")) job.Files.Add(stem + ".txt");
                    return;
                }
                job.Note = "ffmpeg failed (" + err + "); the clip is saved as .avi.";
            }
            else job.Note = "ffmpeg was not found, so the clip is an .avi (MJPEG). Set the ffmpeg path in the recorder to get MP4.";
            job.Files.Add(avi);
            if (wav != null) job.Files.Add(wav);
            if (!string.IsNullOrEmpty(caption)) { File.WriteAllText(stem + ".txt", caption); job.Files.Add(stem + ".txt"); }
        }

        static string Transcode(string ffmpeg, string input, string audio, string output, string caption, int w, int h, bool vertical, int crf, int kbps, out bool captionDropped)
        {
            captionDropped = false;
            string textFile = null;
            try
            {
                if (!string.IsNullOrEmpty(caption))
                {
                    textFile = output + ".caption.txt";
                    int fontSize = Math.Max(14, (int)Math.Round((vertical ? w * 0.065 : h * 0.05)));
                    int maxChars = Math.Max(10, (int)(w * 0.86 / (fontSize * 0.56)));
                    File.WriteAllText(textFile, Wrap(caption, maxChars), new UTF8Encoding(false));
                    string filter = "drawtext=textfile='" + FilterPath(textFile) + "'" + FontPart() + ":fontsize=" + fontSize +
                                    ":fontcolor=white:borderw=3:bordercolor=black@0.9:box=1:boxcolor=black@0.35:boxborderw=" + (fontSize / 3) +
                                    ":line_spacing=" + (fontSize / 5) + ":x=(w-text_w)/2:y=h-text_h-h*0.08";
                    string err = Ffmpeg(ffmpeg, input, audio, output, filter, crf, kbps);
                    if (err == null) return null;
                    captionDropped = true;
                }
                return Ffmpeg(ffmpeg, input, audio, output, null, crf, kbps);
            }
            finally { if (textFile != null) try { File.Delete(textFile); } catch { } }
        }

        static string Ffmpeg(string ffmpeg, string input, string audio, string output, string filter, int crf, int kbps)
        {
            var psi = new ProcessStartInfo(ffmpeg)
            {
                UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true,
            };
            foreach (var a in new[] { "-y", "-hide_banner", "-loglevel", "error", "-i", input })
                psi.ArgumentList.Add(a);
            if (audio != null) { psi.ArgumentList.Add("-i"); psi.ArgumentList.Add(audio); }
            if (filter != null) { psi.ArgumentList.Add("-vf"); psi.ArgumentList.Add(filter); }
            foreach (var a in new[] { "-c:v", "libx264", "-preset", "veryfast", "-crf", crf.ToString(), "-pix_fmt", "yuv420p", "-movflags", "+faststart" })
                psi.ArgumentList.Add(a);
            if (audio != null)
                foreach (var a in new[] { "-map", "0:v", "-map", "1:a", "-c:a", "aac", "-b:a", kbps + "k", "-shortest" })
                    psi.ArgumentList.Add(a);
            foreach (var a in new[] { output })
                psi.ArgumentList.Add(a);
            try
            {
                using (var p = Process.Start(psi))
                {
                    var stderr = p.StandardError.ReadToEndAsync();
                    p.StandardOutput.ReadToEndAsync();
                    if (!p.WaitForExit(180000)) { try { p.Kill(); } catch { } return "timeout"; }
                    if (p.ExitCode != 0) return "exit " + p.ExitCode + " " + Trim(stderr.Result);
                }
                return File.Exists(output) && new FileInfo(output).Length > 0 ? null : "no output";
            }
            catch (Exception e) { return e.Message; }
        }

        static string Trim(string s) { s = (s ?? "").Trim(); return s.Length > 200 ? s.Substring(0, 200) : s; }

        static string FilterPath(string p) => p.Replace('\\', '/').Replace(":", "\\:").Replace("'", "\\'");

        static string FontPart()
        {
            string f = FfmpegLocator.FindFont();
            return f == null ? "" : ":fontfile='" + FilterPath(f) + "'";
        }

        /// <summary>Breaks a caption into lines of at most <paramref name="maxChars"/> characters at spaces.</summary>
        public static string Wrap(string text, int maxChars)
        {
            var sb = new StringBuilder();
            int line = 0;
            foreach (var word in text.Replace("\r", "").Split(new[] { ' ', '\n' }, StringSplitOptions.RemoveEmptyEntries))
            {
                if (line > 0 && line + 1 + word.Length > maxChars) { sb.Append('\n'); line = 0; }
                else if (line > 0) { sb.Append(' '); line++; }
                sb.Append(word); line += word.Length;
            }
            return sb.ToString();
        }

        public static string Json(string s)
        {
            if (s == null) return "null";
            var sb = new StringBuilder("\"");
            foreach (char c in s)
            {
                if (c == '"') sb.Append("\\\""); else if (c == '\\') sb.Append("\\\\");
                else if (c == '\n') sb.Append("\\n"); else if (c == '\r') sb.Append("\\r"); else if (c == '\t') sb.Append("\\t");
                else if (c < 0x20) sb.Append("\\u").Append(((int)c).ToString("x4")); else sb.Append(c);
            }
            return sb.Append('"').ToString();
        }

        /// <summary>A file-name-safe version of a caption.</summary>
        public static string Slug(string s, int max = 32)
        {
            if (string.IsNullOrWhiteSpace(s)) return "";
            var sb = new StringBuilder();
            foreach (char c in s.Trim().ToLowerInvariant())
            {
                if (char.IsLetterOrDigit(c) && c < 128) sb.Append(c);
                else if (sb.Length > 0 && sb[sb.Length - 1] != '-') sb.Append('-');
                if (sb.Length >= max) break;
            }
            return sb.ToString().Trim('-');
        }
    }

    /// <summary>Finds ffmpeg and a font for captions.</summary>
    public static class FfmpegLocator
    {
        static string s_cached;
        static bool s_searched;
        static string s_font;
        static bool s_fontSearched;

        public static string Resolve(string configured)
        {
            if (!string.IsNullOrWhiteSpace(configured)) return File.Exists(configured) ? configured : null;
            if (s_searched) return s_cached;
            s_searched = true;
            var candidates = new List<string>();
            string env = Environment.GetEnvironmentVariable("AGES_FFMPEG");
            if (!string.IsNullOrEmpty(env)) candidates.Add(env);
            string exe = Environment.OSVersion.Platform == PlatformID.Win32NT ? "ffmpeg.exe" : "ffmpeg";
            try
            {
                string dataDir = UnityEngine.Application.dataPath;
                candidates.Add(Path.Combine(dataDir, "..", exe));
                candidates.Add(Path.Combine(dataDir, "..", "ffmpeg", exe));
                candidates.Add(Path.Combine(dataDir, "..", "tools", exe));
            }
            catch { /* not on the main thread */ }
            foreach (var dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator))
                if (!string.IsNullOrWhiteSpace(dir)) candidates.Add(Path.Combine(dir.Trim(), exe));
            s_cached = candidates.FirstOrDefault(c => { try { return File.Exists(c); } catch { return false; } });
            return s_cached;
        }

        /// <summary>Call on the main thread before saving so the data path is known.</summary>
        public static void Prime(string configured) => Resolve(configured);

        public static void Forget() { s_searched = false; s_cached = null; s_fontSearched = false; s_font = null; }

        public static string FindFont()
        {
            if (s_fontSearched) return s_font;
            s_fontSearched = true;
            string[] fixedPaths =
            {
                "C:/Windows/Fonts/arialbd.ttf", "C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/segoeui.ttf",
                "/System/Library/Fonts/Supplemental/Arial Bold.ttf", "/Library/Fonts/Arial.ttf",
                "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
                "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
            };
            s_font = fixedPaths.FirstOrDefault(File.Exists);
            if (s_font == null && Directory.Exists("/usr/share/fonts"))
            {
                try
                {
                    foreach (string name in new[] { "LiberationSans-Bold.ttf", "DejaVuSans-Bold.ttf", "DejaVuSans.ttf", "LiberationSans-Regular.ttf" })
                    {
                        s_font = Directory.EnumerateFiles("/usr/share/fonts", name, SearchOption.AllDirectories).FirstOrDefault();
                        if (s_font != null) break;
                    }
                }
                catch { }
            }
            return s_font;
        }
    }
}
