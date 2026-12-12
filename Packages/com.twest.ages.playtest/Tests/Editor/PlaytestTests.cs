// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Text;
using System.Threading;
using Ages.EditorKit;
using Ages.Playtest.Editor;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;
using Debug = UnityEngine.Debug;

namespace Ages.Playtest.Tests
{
    public sealed class PlaytestTests
    {
        string _dir;

        [SetUp]
        public void SetUp()
        {
            _dir = Path.Combine(Path.GetTempPath(), "ages-playtest-test-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(_dir);
        }

        [TearDown]
        public void TearDown()
        {
            PlaytestConfig.Reload();
            PlaytestBuildInfo.ForTests(null);
            Redactor.ForTests(null, null);
            try { Directory.Delete(_dir, true); } catch { }
        }

        // ---- privacy ----

        [Test]
        public void RedactorRemovesUserNamesPathsEmailsAndSecrets()
        {
            string homeRoot = "/" + "home/tester42";
            Redactor.ForTests("tester42", homeRoot, "PLAYBOX9");
            string text = "Loading " + homeRoot + "/Games/x.dat and C:\\Users\\Tester42\\AppData\\Local\\y.log, mail me at someone@example.com, " +
                          "user tester42 crashed on playbox9. https://discord.com/api/web" + "hooks/1234567890/abcDEF-ghi_JKL Bearer abcdefghijklmnop12345";
            string clean = Redactor.Scrub(text);
            StringAssert.DoesNotContain("tester42", clean.ToLowerInvariant().Replace("<user>", ""));
            StringAssert.DoesNotContain("someone@example.com", clean);
            StringAssert.DoesNotContain("abcDEF", clean);
            StringAssert.DoesNotContain("abcdefghijklmnop12345", clean);
            StringAssert.DoesNotContain("playbox9", clean.ToLowerInvariant());
            StringAssert.Contains("<user>", clean);
            StringAssert.Contains("<email>", clean);
            StringAssert.Contains("<webhook>", clean);
        }

        [Test]
        public void ReportJsonHasNoMachineNameOrUserFields()
        {
            var r = new PlaytestReport { settings = MachineSettings.Capture() };
            string json = JsonUtility.ToJson(r).ToLowerInvariant();
            StringAssert.DoesNotContain(SystemInfo.deviceName.ToLowerInvariant().Replace("\"", ""), SystemInfo.deviceName.Length > 3 ? json : "");
            StringAssert.DoesNotContain("devicename", json);
            StringAssert.DoesNotContain("username", json);
        }

        // ---- config ----

        [Test]
        public void ConfigReadsFileAndEnvironmentWins()
        {
            string file = Path.Combine(_dir, "ages-playtest.json");
            File.WriteAllText(file, "{\"webhookUrl\":\"http://file.example/hook\",\"playtestName\":\"Test 1\",\"maxUploadMiB\":3}");
            string oldCfg = Environment.GetEnvironmentVariable("AGES_PLAYTEST_CONFIG"), oldHook = Environment.GetEnvironmentVariable("AGES_PLAYTEST_WEBHOOK");
            try
            {
                Environment.SetEnvironmentVariable("AGES_PLAYTEST_CONFIG", file);
                Environment.SetEnvironmentVariable("AGES_PLAYTEST_WEBHOOK", null);
                PlaytestConfig.Reload();
                Assert.AreEqual("http://file.example/hook", PlaytestConfig.Current.webhookUrl);
                Assert.AreEqual(3f, PlaytestConfig.Current.maxUploadMiB);
                Assert.IsTrue(PlaytestConfig.FileExists());
                Environment.SetEnvironmentVariable("AGES_PLAYTEST_WEBHOOK", "http://env.example/hook");
                PlaytestConfig.Reload();
                Assert.AreEqual("http://env.example/hook", PlaytestConfig.Current.webhookUrl);
            }
            finally
            {
                Environment.SetEnvironmentVariable("AGES_PLAYTEST_CONFIG", oldCfg);
                Environment.SetEnvironmentVariable("AGES_PLAYTEST_WEBHOOK", oldHook);
            }
        }

        [Test]
        public void BuildInfoFallsBackToEditor()
        {
            PlaytestBuildInfo.ForTests(null);
            Assert.AreEqual("editor", PlaytestBuildInfo.Id);
        }

        [Test]
        public void TheRepositoryNeverShipsAnEndpointFile()
        {
            string root = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
            string[] bad = Directory.GetFiles(root, "ages-playtest*.json", SearchOption.TopDirectoryOnly).Concat(Directory.GetFiles(Application.dataPath, "ages-playtest*.json", SearchOption.AllDirectories)).ToArray();
            Assert.IsEmpty(bad, "an endpoint file is in the project: " + string.Join(", ", bad));
        }

        // ---- copies ----

        [Test]
        public void InstanceArgumentsAreRead()
        {
            PlaytestInstance.Parse(new[] { "game", "-ages-copy", "3", "-ages-copies", "4", "-ages-port", "9000", "-ages-autostart" });
            Assert.AreEqual(3, PlaytestInstance.Index); Assert.AreEqual(4, PlaytestInstance.Count);
            Assert.AreEqual(PlaytestRole.Client, PlaytestInstance.Role); Assert.AreEqual(9000, PlaytestInstance.Port); Assert.IsTrue(PlaytestInstance.AutoStart);
            PlaytestInstance.Parse(new[] { "game", "-ages-copy", "1", "-ages-copies", "2" });
            Assert.IsTrue(PlaytestInstance.IsHost);
            PlaytestInstance.Parse(new[] { "game" });
            Assert.AreEqual(PlaytestRole.Solo, PlaytestInstance.Role); Assert.IsFalse(PlaytestInstance.IsMultiCopy);
            PlaytestInstance.Parse(new[] { "game", "-ages-copies", "9" });
            Assert.AreEqual(4, PlaytestInstance.Count, "at most 4 copies");
        }

        [Test]
        public void LauncherStartsAndStopsOnlyItsOwnCopies()
        {
            if (Application.platform != RuntimePlatform.LinuxEditor) Assert.Ignore("uses a shell script as the fake game");
            string exe = Path.Combine(_dir, "fakegame.sh");
            File.WriteAllText(exe, "#!/bin/sh\necho \"$@\" > \"$(dirname \"$0\")/args-$$.txt\"\nsleep 30\n");
            Process.Start(new ProcessStartInfo("chmod", "+x \"" + exe + "\"") { UseShellExecute = false })?.WaitForExit();
            var procs = PlaytestLauncher.Launch(exe, 3, 7800, "-foo", Path.Combine(_dir, "logs"));
            try
            {
                Assert.AreEqual(3, procs.Count);
                var sw = Stopwatch.StartNew();
                while (Directory.GetFiles(_dir, "args-*.txt").Length < 3 && sw.ElapsedMilliseconds < 5000) Thread.Sleep(50);
                var args = Directory.GetFiles(_dir, "args-*.txt").Select(File.ReadAllText).ToList();
                Assert.AreEqual(3, args.Count);
                foreach (int i in new[] { 1, 2, 3 }) Assert.IsTrue(args.Any(a => a.Contains("-ages-copy " + i + " -ages-copies 3 -ages-port 7800")), "copy " + i);
                Assert.IsTrue(args.All(a => a.Contains("-foo") && a.Contains("-ages-autostart")));
            }
            finally { PlaytestLauncher.StopAll(); }
            Assert.AreEqual(0, PlaytestLauncher.RunningCount());
        }

        // ---- stats and telemetry ----

        [Test]
        public void FrameStatsSummarize()
        {
            var f = new FrameStats();
            for (int i = 0; i < 990; i++) f.Add(0.010f);
            for (int i = 0; i < 10; i++) f.Add(0.100f);
            f.Update();
            var s = f.Summary();
            Assert.AreEqual(1000, s.frames);
            Assert.AreEqual(100f, s.avg, 12f);
            Assert.AreEqual(10f, s.min, 1.1f);
            Assert.AreEqual(1f, s.percentOver33ms, 0.01f);
            Assert.Greater(f.MemoryMiB, 0f);
        }

        [Test]
        public void TelemetryCountsJobsFailsDeathsAndWhereTheTesterQuit()
        {
            var t = new TelemetryRecorder("b1") { Enabled = true };
            t.SceneChanged("Town");
            t.JobStarted("Board windows"); t.Death(); t.JobEnded("Board windows", false);
            t.JobStarted("Board windows"); t.JobEnded("Board windows", true);
            t.JobStarted("Tarp roof"); t.Checkpoint("Roof, landfall");
            t.SetPosition(new Vector3(123f, 0f, -47f));
            var d = t.Snapshot(new FrameStats(), true);
            var board = d.jobs.Find(j => j.job == "Board windows");
            Assert.AreEqual(2, board.started); Assert.AreEqual(1, board.completed); Assert.AreEqual(1, board.failed); Assert.AreEqual(1, board.deaths);
            Assert.AreEqual("Town", d.quitScene); Assert.AreEqual("Roof, landfall", d.quitCheckpoint); Assert.AreEqual("Tarp roof", d.quitJob);
            Assert.AreEqual(12, d.quitCellX); Assert.AreEqual(-5, d.quitCellZ);
            var back = JsonUtility.FromJson<TelemetryData>(t.ToJson(new FrameStats(), true));
            Assert.AreEqual(d.sessionId, back.sessionId);
            Assert.AreEqual(1, back.scenes.Count);
        }

        [Test]
        public void TelemetryRecordsNothingWithoutConsent()
        {
            var t = new TelemetryRecorder("b1");
            t.SceneChanged("Town"); t.JobStarted("X"); t.Death("X"); t.JobEnded("X", false); t.Event("e");
            Assert.IsEmpty(t.Data.jobs); Assert.IsEmpty(t.Data.events); Assert.IsNull(t.Write(new FrameStats(), true));
        }

        [Test]
        public void AggregateAddsUpSessions()
        {
            for (int i = 0; i < 3; i++)
            {
                var t = new TelemetryRecorder("b9") { Enabled = true };
                t.SceneChanged(i < 2 ? "Town" : "Port");
                t.JobStarted("Tarp roof"); t.JobEnded("Tarp roof", i == 0);
                t.Data.surveyFun = 3 + i % 2;
                File.WriteAllText(Path.Combine(_dir, "s" + i + ".json"), t.ToJson(new FrameStats(), true));
            }
            var s = TelemetryAggregate.FromFolder(_dir);
            Assert.AreEqual(3, s.sessions);
            Assert.AreEqual(2, s.quitPlaces["Town"]);
            Assert.AreEqual(3, s.jobs["Tarp roof"].started); Assert.AreEqual(2, s.jobs["Tarp roof"].failed);
            StringAssert.Contains("Where players quit", TelemetryAggregate.Format(s));
        }

        // ---- reports and uploads ----

        [Serializable] class Embed { public string title, description; public Field[] fields; }
        [Serializable] class Field { public string name, value; }
        [Serializable] class Probe { public string username; public Embed[] embeds; }

        static PlaytestReport SampleReport(string kind = "bug") => new PlaytestReport
        {
            kind = kind, text = "The \"tarp\" clipped through the roof\nand @everyone fell over", buildId = "20261212-1530-abc1234", sessionId = "s1", scene = "Town", position = "1.0, 2.0, 3.0",
            sessionSeconds = 754, fps = new FpsSummary { frames = 100, avg = 58, low1 = 41, min = 22 }, memoryMiB = 1234,
            settings = new MachineSettings { gpu = "Test GPU", os = "Linux", resolution = "1920x1080", qualityLevel = "High" },
            surveyFun = 4, surveyConfusing = "the map", surveyLaugh = "the goat",
        };

        [Test]
        public void DiscordPayloadIsValidJsonWithNoMentionsAndLimitedSize()
        {
            var r = SampleReport();
            r.text = new string('x', 5000) + "\"quoted\"\n";
            string json = DiscordPayload.Build(r, new[] { "report.json", "screenshot.png" }, new[] { "clip.mp4 (30.0 MiB)" });
            var probe = JsonUtility.FromJson<Probe>(json);
            Assert.AreEqual("AGES Playtest", probe.username);
            Assert.AreEqual("Bug report", probe.embeds[0].title);
            Assert.LessOrEqual(probe.embeds[0].description.Length, 1800);
            Assert.IsTrue(probe.embeds[0].fields.Any(f => f.name == "Build" && f.value == "20261212-1530-abc1234"));
            Assert.IsTrue(probe.embeds[0].fields.Any(f => f.name == "Not uploaded" && f.value.Contains("clip.mp4")));
            StringAssert.Contains("\"allowed_mentions\":{\"parse\":[]}", json);
            var survey = JsonUtility.FromJson<Probe>(DiscordPayload.Build(SampleReport("survey"), null, null));
            StringAssert.Contains("the goat", survey.embeds[0].description);
            Assert.AreEqual("Survey: fun 4/5", survey.embeds[0].title);
        }

        [Test]
        public void ChoosePutsSmallFilesFirstAndSkipsWhatDoesNotFit()
        {
            File.WriteAllText(Path.Combine(_dir, "report.json"), "{}");
            File.WriteAllBytes(Path.Combine(_dir, "screenshot.png"), new byte[2000]);
            File.WriteAllBytes(Path.Combine(_dir, "clip.mp4"), new byte[3 * 1024 * 1024]);
            File.WriteAllText(Path.Combine(_dir, "sent.json"), "{}");
            var skipped = new List<string>();
            var files = ReportUploader.Choose(_dir, 1f, skipped).Select(Path.GetFileName).ToList();
            CollectionAssert.AreEqual(new[] { "report.json", "screenshot.png" }, files);
            Assert.AreEqual(1, skipped.Count); StringAssert.StartsWith("clip.mp4", skipped[0]);
            Assert.AreEqual(3, ReportUploader.Choose(_dir, 10f, new List<string>()).Count);
        }

        sealed class FakeServer : IDisposable
        {
            public readonly HttpListener listener = new HttpListener();
            public readonly string url;
            public volatile string contentType, auth, path, body;
            public volatile int status = 200;
            public byte[] raw;

            public FakeServer()
            {
                int port = new System.Random().Next(20000, 40000);
                url = "http://127.0.0.1:" + port + "/";
                listener.Prefixes.Add(url);
                listener.Start();
                new Thread(Loop) { IsBackground = true }.Start();
            }

            void Loop()
            {
                try
                {
                    var ctx = listener.GetContext();
                    contentType = ctx.Request.ContentType; auth = ctx.Request.Headers["Authorization"]; path = ctx.Request.Url.PathAndQuery;
                    using (var ms = new MemoryStream()) { ctx.Request.InputStream.CopyTo(ms); raw = ms.ToArray(); }
                    body = Encoding.UTF8.GetString(raw);
                    ctx.Response.StatusCode = status;
                    var ok = Encoding.UTF8.GetBytes("{}");
                    ctx.Response.OutputStream.Write(ok, 0, ok.Length);
                    ctx.Response.Close();
                }
                catch (Exception) { }
            }

            public void Dispose() { try { listener.Stop(); listener.Close(); } catch { } }
        }

        string MakeReportFolder(PlaytestReport r)
        {
            string dir = Path.Combine(_dir, "report");
            Directory.CreateDirectory(dir);
            ReportFolder.Write(dir, r);
            File.WriteAllBytes(Path.Combine(dir, "screenshot.png"), new byte[] { 137, 80, 78, 71, 1, 2, 3 });
            File.WriteAllText(Path.Combine(dir, "log.txt"), "line one\nline two");
            return dir;
        }

        static IEnumerator Wait(Func<bool> done, float seconds = 20f)
        {
            var sw = Stopwatch.StartNew();
            while (!done() && sw.Elapsed.TotalSeconds < seconds) yield return null;
        }

        [UnityTest]
        public IEnumerator WebhookUploadSendsMultipartWithPayloadAndFiles()
        {
            using (var server = new FakeServer())
            {
                string dir = MakeReportFolder(SampleReport());
                var cfg = new PlaytestConfig { webhookUrl = server.url + "api/webhooks/1/token", maxUploadMiB = 5 };
                UploadResult result = null;
                EditorCoroutine.Run(ReportUploader.Send(dir, cfg, r => result = r));
                yield return Wait(() => result != null);
                Assert.IsNotNull(result, "the upload did not finish");
                Assert.IsTrue(result.ok, result.message);
                StringAssert.StartsWith("multipart/form-data", server.contentType);
                StringAssert.Contains("wait=true", server.path);
                StringAssert.Contains("name=\"payload_json\"", server.body);
                StringAssert.Contains("name=\"files[0]\"; filename=\"report.json\"", server.body);
                StringAssert.Contains("filename=\"screenshot.png\"", server.body);
                StringAssert.Contains("line two", server.body);
                Assert.IsTrue(ReportFolder.IsSent(dir));
            }
        }

        [UnityTest]
        public IEnumerator ReceiverUploadSendsTokenAndReportField()
        {
            using (var server = new FakeServer())
            {
                string dir = MakeReportFolder(SampleReport("feedback"));
                var cfg = new PlaytestConfig { endpointUrl = server.url, endpointToken = "tok-123456789012", maxUploadMiB = 5 };
                UploadResult result = null;
                EditorCoroutine.Run(ReportUploader.Send(dir, cfg, r => result = r));
                yield return Wait(() => result != null);
                Assert.IsTrue(result != null && result.ok, result?.message);
                Assert.AreEqual("Bearer tok-123456789012", server.auth);
                StringAssert.StartsWith("/report", server.path);
                StringAssert.Contains("name=\"report\"", server.body);
                StringAssert.Contains("\"kind\": \"feedback\"", server.body);
            }
        }

        [UnityTest]
        public IEnumerator FailedUploadKeepsTheReportForARetryAndNeverLogsTheAddress()
        {
            using (var server = new FakeServer { status = 500 })
            {
                string dir = MakeReportFolder(SampleReport());
                var cfg = new PlaytestConfig { webhookUrl = server.url + "api/webhooks/99/secretSecretSecret" };
                UploadResult result = null;
                EditorCoroutine.Run(ReportUploader.Send(dir, cfg, r => result = r));
                yield return Wait(() => result != null);
                Assert.IsFalse(result.ok);
                StringAssert.DoesNotContain("secretSecretSecret", result.message);
                Assert.IsFalse(ReportFolder.IsSent(dir));
            }
        }

        [Test]
        public void NoEndpointMeansNothingIsSent()
        {
            string dir = MakeReportFolder(SampleReport());
            UploadResult result = null;
            var e = ReportUploader.Send(dir, new PlaytestConfig(), r => result = r);
            while (e.MoveNext()) { }
            Assert.IsFalse(result.ok);
            StringAssert.Contains("no endpoint", result.message);
        }

        [Test]
        public void ReportFolderRoundTrip()
        {
            string dir = MakeReportFolder(SampleReport());
            var back = ReportFolder.Read(dir);
            Assert.AreEqual("Town", back.scene); Assert.AreEqual("Test GPU", back.settings.gpu); Assert.AreEqual(4, back.surveyFun);
        }

        // ---- builder ----

        [Test]
        public void BuildIdAndFiles()
        {
            Assert.AreEqual("20261212-1530-abc1234", PlaytestBuilder.MakeBuildId(new DateTime(2026, 12, 12, 15, 30, 0), "abc1234", false));
            Assert.AreEqual("20261212-1530-abc1234-dirty", PlaytestBuilder.MakeBuildId(new DateTime(2026, 12, 12, 15, 30, 0), "abc1234", true));
            Assert.AreEqual("20261212-1530", PlaytestBuilder.MakeBuildId(new DateTime(2026, 12, 12, 15, 30, 0), "", false));
            var info = JsonUtility.FromJson<PlaytestBuildInfo>(PlaytestBuilder.BuildInfoJson("id1", "abc", "linux", "Game"));
            Assert.AreEqual("id1", info.buildId); Assert.AreEqual("linux", info.platform);
        }

        [Test]
        public void BuildConfigCarriesTheEndpointOnlyWhenTheDeveloperHasOne()
        {
            var spec = new PlaytestBuildSpec { playtestName = "Playtest 2", surveyOnQuit = true };
            var none = JsonUtility.FromJson<PlaytestConfig>(PlaytestBuilder.ConfigJson(spec, new PlaytestConfig()));
            Assert.IsFalse(none.HasEndpoint);
            var with = JsonUtility.FromJson<PlaytestConfig>(PlaytestBuilder.ConfigJson(spec, new PlaytestConfig { webhookUrl = "http://x/y", endpointToken = "t" }));
            Assert.AreEqual("http://x/y", with.webhookUrl); Assert.AreEqual("Playtest 2", with.playtestName);
        }

        [Test]
        public void SteamFilesAndReadme()
        {
            string app = PlaytestBuilder.SteamAppBuildVdf("123", "b1", "124", "125", "..");
            StringAssert.Contains("\"AppID\" \"123\"", app); StringAssert.Contains("\"124\" \"depot_windows.vdf\"", app); StringAssert.Contains("\"125\" \"depot_linux.vdf\"", app);
            StringAssert.Contains("YOUR_PLAYTEST_APP_ID", PlaytestBuilder.SteamAppBuildVdf("", "b1", "", null, ".."));
            StringAssert.Contains("\"LocalPath\" \"Game-b1-windows/*\"", PlaytestBuilder.SteamDepotVdf("124", "Game-b1-windows"));
            var spec = new PlaytestBuildSpec { gameName = "Game", recordClips = true };
            string readme = PlaytestBuilder.ReadmeText(spec, "b1", "linux", true);
            StringAssert.Contains("chmod +x", readme); StringAssert.Contains("F8", readme); StringAssert.Contains("No name, no account", readme);
        }

        [Test]
        public void EndpointFileSavesOutsideTheProject()
        {
            string path = Path.Combine(_dir, "endpoint.json");
            PlaytestEndpointFile.Save(new PlaytestConfig { webhookUrl = "http://x/y" }, path);
            Assert.AreEqual("http://x/y", JsonUtility.FromJson<PlaytestConfig>(File.ReadAllText(path)).webhookUrl);
            Assert.IsFalse(PlaytestEndpointFile.InsideProject(path));
            Assert.IsFalse(PlaytestEndpointFile.InsideProject(PlaytestEndpointFile.DefaultPath), "the default file is in the user's config folder");
            Assert.IsTrue(PlaytestEndpointFile.InsideProject(Path.Combine(Application.dataPath, "x.json")));
        }

        [Test]
        public void EditorAuditHasNoErrors()
        {
            var errors = AgesEditorAudit.Run("com.twest.ages.playtest").Where(i => i.Severity == AgesSeverity.Error).Select(i => i.Message).ToList();
            Assert.IsEmpty(errors, string.Join("\n", errors));
        }
    }
}
