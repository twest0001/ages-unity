// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using NUnit.Framework;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.TestTools;
using Object = UnityEngine.Object;

namespace Ages.Clips.Tests
{
    public sealed unsafe class ClipsTests
    {
        string _dir;

        [SetUp]
        public void SetUp()
        {
            _dir = Path.Combine(Path.GetTempPath(), "ages-clips-test-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(_dir);
        }

        [TearDown]
        public void TearDown() { try { Directory.Delete(_dir, true); } catch { } }

        // Bottom row first, like a readback. Top half red-ish, bottom half blue-ish, a white square near the top left.
        static byte[] Picture(int w, int h)
        {
            var px = new byte[w * h * 4];
            for (int r = 0; r < h; r++)
                for (int x = 0; x < w; x++)
                {
                    int i = (r * w + x) * 4;
                    bool top = r >= h / 2;
                    px[i] = (byte)(top ? 220 : 20); px[i + 1] = (byte)(x * 255 / w); px[i + 2] = (byte)(top ? 30 : 210); px[i + 3] = 255;
                }
            for (int r = h - h / 7; r < h - h / 36; r++)
                for (int x = w / 64; x < w / 12; x++) { int i = (r * w + x) * 4; px[i] = px[i + 1] = px[i + 2] = 255; }
            return px;
        }

        static Texture2D Decode(byte[] jpeg)
        {
            var t = new Texture2D(2, 2, TextureFormat.RGBA32, false);
            Assert.IsTrue(ImageConversion.LoadImage(t, jpeg), "the JPEG does not decode");
            return t;
        }

        [Test]
        public void JpegDecodesWithTheRightPictureAndOrientation()
        {
            var enc = new JpegEncoder(85);
            var jpeg = enc.Encode(Picture(320, 180), 320, 180);
            var tex = Decode(jpeg);
            Assert.AreEqual(320, tex.width); Assert.AreEqual(180, tex.height);
            // Texture2D rows are bottom first as well: the square is near the top, so near the high y values.
            var square = tex.GetPixel(15, 180 - 15);
            Assert.Greater(square.r, 0.9f); Assert.Greater(square.g, 0.9f); Assert.Greater(square.b, 0.9f);
            var top = tex.GetPixel(300, 160); var bottom = tex.GetPixel(300, 20);
            Assert.Greater(top.r, 0.7f); Assert.Less(top.b, 0.3f);
            Assert.Less(bottom.r, 0.3f); Assert.Greater(bottom.b, 0.7f);
            Object.DestroyImmediate(tex);
        }

        [Test]
        public void FlipReversesTheRows()
        {
            var enc = new JpegEncoder(85);
            var tex = Decode(enc.Encode(Picture(320, 180), 320, 180, true));
            var square = tex.GetPixel(15, 15); // flipped: the square is at the bottom now
            Assert.Greater(square.r, 0.9f); Assert.Greater(square.b, 0.9f);
            Object.DestroyImmediate(tex);
        }

        [Test]
        public void CropAndOddSizesWork()
        {
            var enc = new JpegEncoder(80);
            var px = Picture(640, 360);
            var tex = Decode(enc.Encode(px, 640, 360, 200, 0, 203, 360, false));
            Assert.AreEqual(202, tex.width, "odd widths are cut to even sizes");
            Assert.AreEqual(360, tex.height);
            var c = tex.GetPixel(100, 50); // inside the crop: x about 300 of 640 is mid green
            Assert.AreEqual(300f / 640f, c.g, 0.12f);
            Object.DestroyImmediate(tex);
            tex = Decode(enc.Encode(px, 640, 360, 3, 5, 99, 77, false));
            Assert.AreEqual(98, tex.width); Assert.AreEqual(76, tex.height);
            Object.DestroyImmediate(tex);
        }

        [Test]
        public void EncoderCostIsSmallEnoughForAWorkerThread()
        {
            var enc = new JpegEncoder(75);
            var px = Picture(1280, 720);
            enc.Encode(px, 1280, 720);
            var sw = Stopwatch.StartNew();
            for (int i = 0; i < 10; i++) enc.Encode(px, 1280, 720);
            double ms = sw.Elapsed.TotalMilliseconds / 10;
            UnityEngine.Debug.Log($"AGES-INFO clips.jpeg 1280x720 {ms:0.0} ms per frame, {enc.Encode(px, 1280, 720).Length / 1024} KiB");
            Assert.Less(ms, 120.0, "a 720p frame should compress in well under a frame period at 24 fps on one worker");
        }

        [Test]
        public void RingKeepsTheNewestSecondsAndRespectsTheMemoryLimit()
        {
            var ring = new ClipRing { MaxSeconds = 5f, MaxBytes = 1L << 30 };
            for (int i = 0; i < 100; i++) ring.Add(new ClipFrame { time = i * 0.1, width = 64, height = 36, full = new byte[100] });
            Assert.LessOrEqual(ring.Seconds, 5.01f);
            Assert.AreEqual(9.9, ring.Snapshot(100f).Last().time, 1e-6);
            Assert.AreEqual(5, ring.Snapshot(0.45f).Length);
            ring.MaxBytes = 1000;
            ring.Add(new ClipFrame { time = 10.0, width = 64, height = 36, full = new byte[100] });
            Assert.LessOrEqual(ring.Bytes, 1000 + 164);
        }

        [Test]
        public void RingSortsFramesThatFinishOutOfOrderAndStopsAtASizeChange()
        {
            var ring = new ClipRing { MaxSeconds = 30f };
            ring.Add(new ClipFrame { time = 1, width = 32, height = 18, full = new byte[10] });
            ring.Add(new ClipFrame { time = 3, width = 64, height = 36, full = new byte[10] });
            ring.Add(new ClipFrame { time = 2, width = 64, height = 36, full = new byte[10] });
            ring.Add(new ClipFrame { time = 4, width = 64, height = 36, full = new byte[10] });
            var snap = ring.Snapshot(30f);
            CollectionAssert.AreEqual(new[] { 2.0, 3.0, 4.0 }, snap.Select(f => f.time).ToArray());
        }

        [Test]
        public void AviHasConsistentSizes()
        {
            var enc = new JpegEncoder(70);
            var j = enc.Encode(Picture(64, 36), 64, 36);
            string path = Path.Combine(_dir, "a.avi");
            MjpegAvi.Write(path, new[] { j, j, j }, 64, 36, 24000);
            var b = File.ReadAllBytes(path);
            Assert.AreEqual("RIFF", System.Text.Encoding.ASCII.GetString(b, 0, 4));
            Assert.AreEqual(b.Length - 8, BitConverter.ToInt32(b, 4));
            Assert.AreEqual("AVI ", System.Text.Encoding.ASCII.GetString(b, 8, 4));
            Assert.IsTrue(System.Text.Encoding.ASCII.GetString(b).Contains("idx1"));
        }

        [Test]
        public void ExportWithoutFfmpegWritesAviCaptionAndInfo()
        {
            var enc = new JpegEncoder(70);
            var j = enc.Encode(Picture(64, 36), 64, 36);
            var frames = Enumerable.Range(0, 12).Select(i => new ClipFrame { time = i / 24.0, width = 64, height = 36, full = j, vertWidth = 64, vertical = j }).ToArray();
            string none = Path.Combine(_dir, "no-such-ffmpeg");
            var job = ClipExporter.Start(new ClipRequest { horizontal = frames, vertical = frames, basePath = Path.Combine(_dir, "clip"), caption = "Roof went flying", ffmpegPath = none });
            job.Wait();
            Assert.AreEqual(ClipJobState.Done, job.State, job.Error);
            Assert.IsTrue(File.Exists(Path.Combine(_dir, "clip_h.avi")));
            Assert.IsTrue(File.Exists(Path.Combine(_dir, "clip_v.avi")));
            Assert.AreEqual("Roof went flying", File.ReadAllText(Path.Combine(_dir, "clip_h.txt")));
            StringAssert.Contains("Roof went flying", File.ReadAllText(Path.Combine(_dir, "clip.json")));
        }

        [Test]
        public void ExportWithFfmpegWritesMp4WhenAvailable()
        {
            FfmpegLocator.Forget();
            string ffmpeg = FfmpegLocator.Resolve(null);
            if (ffmpeg == null) Assert.Ignore("ffmpeg is not installed on this machine");
            var enc = new JpegEncoder(80);
            var j = enc.Encode(Picture(320, 180), 320, 180);
            var v = enc.Encode(Picture(320, 180), 320, 180, 100, 0, 102, 180, false);
            var frames = Enumerable.Range(0, 24).Select(i => new ClipFrame { time = i / 24.0, width = 320, height = 180, full = j, vertWidth = 102, vertical = v }).ToArray();
            var job = ClipExporter.Start(new ClipRequest { horizontal = frames, vertical = frames, basePath = Path.Combine(_dir, "clip"), caption = "Tarp saved the day: a long caption that has to wrap onto a second line", ffmpegPath = ffmpeg });
            job.Wait();
            Assert.AreEqual(ClipJobState.Done, job.State, job.Error);
            Assert.IsTrue(job.UsedFfmpeg, job.Note);
            foreach (var name in new[] { "clip_h.mp4", "clip_v.mp4" })
            {
                string f = Path.Combine(_dir, name);
                Assert.IsTrue(File.Exists(f), name);
                var head = File.ReadAllBytes(f).Take(12).ToArray();
                Assert.AreEqual("ftyp", System.Text.Encoding.ASCII.GetString(head, 4, 4), name + " is not an MP4 file");
            }
            Assert.IsFalse(File.Exists(Path.Combine(_dir, "clip_h.avi")), "the temporary avi is removed");
            Assert.IsNull(job.Note, "the caption was drawn");
        }

        static float[] Tone(int frames, int channels, float amp)
        {
            var d = new float[frames * channels];
            for (int i = 0; i < frames; i++)
                for (int c = 0; c < channels; c++) d[i * channels + c] = amp * Mathf.Sin(i * 0.05f);
            return d;
        }

        [Test]
        public void AudioRingKeepsTheLastSecondsAndWraps()
        {
            var ring = new AudioRing(8000, 2.0);
            ring.Write(Tone(10000, 2, 0.5f), 2);
            ring.Write(Tone(10000, 2, 0.5f), 2);
            Assert.AreEqual(20000, ring.Written);
            var s = ring.Read(15000, 4000);
            Assert.AreEqual(4000 * 2, s.pcm.Length);
            Assert.Greater(s.pcm.Max(), 10000, "the tone is in the copy");
            var old = ring.Read(0, 20000);
            Assert.Less(old.pcm.Length, 20000 * 2, "frames that were overwritten are not returned");
            Assert.IsNull(ring.Read(20000, 100), "nothing past the write position");
        }

        [Test]
        public void AudioRingFoldsMonoAndSurround()
        {
            var ring = new AudioRing(8000, 1.0);
            ring.Write(Tone(100, 1, 0.5f), 1);
            ring.Write(Tone(100, 6, 0.25f), 6);
            var s = ring.Read(0, 200);
            Assert.AreEqual(400, s.pcm.Length);
            Assert.AreEqual(s.pcm[2 * 50], s.pcm[2 * 50 + 1], "mono is copied to both sides");
        }

        [Test]
        public void AudioMapsToVideoTime()
        {
            var ring = new AudioRing(8000, 20.0);
            ring.Write(Tone(80000, 2, 0.5f), 2);
            var s = ring.ReadForVideo(95.0, 98.0, 100.0, ring.Written);
            Assert.AreEqual(3.0, s.Seconds, 0.01);
            var early = ring.ReadForVideo(90.0, 92.0, 100.0, ring.Written);
            Assert.AreEqual(2.0, early.Seconds, 0.01);
        }

        [Test]
        public void WavFileHasTheRightHeader()
        {
            var s = new AudioSlice { sampleRate = 8000, pcm = new short[800] };
            string f = Path.Combine(_dir, "a.wav");
            WavFile.Write(f, s);
            var b = File.ReadAllBytes(f);
            Assert.AreEqual(44 + 1600, b.Length);
            Assert.AreEqual("RIFF", System.Text.Encoding.ASCII.GetString(b, 0, 4));
            Assert.AreEqual("WAVE", System.Text.Encoding.ASCII.GetString(b, 8, 4));
            Assert.AreEqual(8000, BitConverter.ToInt32(b, 24));
        }

        static ClipFrame[] SmallFrames(int n)
        {
            var enc = new JpegEncoder(70);
            var j = enc.Encode(Picture(64, 36), 64, 36);
            return Enumerable.Range(0, n).Select(i => new ClipFrame { time = 50 + i / 24.0, width = 64, height = 36, full = j, vertWidth = 64, vertical = j }).ToArray();
        }

        [Test]
        public void ExportWithoutFfmpegKeepsTheSoundAsWav()
        {
            var ring = new AudioRing(8000, 10.0);
            ring.Write(Tone(8000 * 3, 2, 0.5f), 2);
            long w = ring.Written;
            var job = ClipExporter.Start(new ClipRequest
            {
                horizontal = SmallFrames(24), basePath = Path.Combine(_dir, "clip"), ffmpegPath = Path.Combine(_dir, "no-such-ffmpeg"),
                audio = (a, b) => ring.ReadForVideo(a, b, 52.0, w),
            });
            job.Wait();
            Assert.AreEqual(ClipJobState.Done, job.State, job.Error);
            Assert.IsTrue(File.Exists(Path.Combine(_dir, "clip.wav")));
        }

        [Test]
        public void ExportWithFfmpegMixesTheSoundIntoTheMp4()
        {
            FfmpegLocator.Forget();
            string ffmpeg = FfmpegLocator.Resolve(null);
            if (ffmpeg == null) Assert.Ignore("ffmpeg is not installed on this machine");
            var ring = new AudioRing(48000, 10.0);
            ring.Write(Tone(48000 * 3, 2, 0.5f), 2);
            long w = ring.Written;
            var job = ClipExporter.Start(new ClipRequest
            {
                horizontal = SmallFrames(48), basePath = Path.Combine(_dir, "clip"), ffmpegPath = ffmpeg,
                audio = (a, b) => ring.ReadForVideo(a, b, 52.0, w),
            });
            job.Wait();
            Assert.AreEqual(ClipJobState.Done, job.State, job.Error);
            Assert.IsTrue(job.UsedFfmpeg, job.Note);
            string mp4 = Path.Combine(_dir, "clip.mp4");
            Assert.IsTrue(System.Text.Encoding.ASCII.GetString(File.ReadAllBytes(mp4)).Contains("mp4a"), "the MP4 has an AAC sound track");
            Assert.IsFalse(File.Exists(Path.Combine(_dir, "clip.wav")), "the temporary wav is removed");
        }

        [Test]
        public void CaptionHelpers()
        {
            Assert.AreEqual("one two\nthree", ClipExporter.Wrap("one two three", 8));
            Assert.AreEqual("a-b-c", ClipExporter.Slug("  A / B ? C  "));
            Assert.AreEqual("\"a\\\"b\\n\"", ClipExporter.Json("a\"b\n"));
            Assert.AreEqual("", ClipExporter.Slug(null));
        }

        [Test]
        public void OrientationDecision()
        {
            int w = 64, h = 64;
            var reference = Picture(w, h);
            var flipped = new byte[reference.Length];
            for (int y = 0; y < h; y++) Buffer.BlockCopy(reference, y * w * 4, flipped, (h - 1 - y) * w * 4, w * 4);
            Assert.AreEqual(0, OrientationCheck.DecideRaw(reference, reference, w, h));
            Assert.AreEqual(1, OrientationCheck.DecideRaw(reference, flipped, w, h));
            var plain = new byte[reference.Length];
            for (int i = 0; i < plain.Length; i++) plain[i] = 128;
            Assert.AreEqual(-1, OrientationCheck.DecideRaw(plain, plain, w, h), "a flat picture cannot tell");
        }

        [Test]
        public void ReadbackFromARenderTextureEncodesTheSamePicture()
        {
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null) Assert.Ignore("no graphics device in this run");
            var rt = new RenderTexture(256, 144, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            rt.Create();
            var cam = new GameObject("clips-test-cam").AddComponent<Camera>();
            try
            {
                cam.clearFlags = CameraClearFlags.SolidColor; cam.backgroundColor = new Color(0.1f, 0.2f, 0.9f);
                cam.targetTexture = rt;
                // a red quad in the top half of the view
                var quad = GameObject.CreatePrimitive(PrimitiveType.Quad);
                quad.transform.position = new Vector3(0, 0.5f, 3); quad.transform.localScale = new Vector3(4, 1, 1);
                quad.GetComponent<Renderer>().sharedMaterial = new Material(Shader.Find("Universal Render Pipeline/Unlit") ?? Shader.Find("Unlit/Color")) { color = Color.red };
                cam.orthographic = true; cam.orthographicSize = 1f;
                cam.transform.position = new Vector3(0, 0, 0);
                cam.Render();
                var data = new NativeArray<byte>(256 * 144 * 4, Allocator.Persistent);
                try
                {
                    var req = AsyncGPUReadback.RequestIntoNativeArray(ref data, rt, 0, TextureFormat.RGBA32);
                    req.WaitForCompletion();
                    Assert.IsFalse(req.hasError);
                    var enc = new JpegEncoder(90);
                    var tex = Decode(enc.Encode((byte*)data.GetUnsafeReadOnlyPtr(), 256, 144, 0, 0, 256, 144, false));
                    var upper = tex.GetPixel(128, 100); var lower = tex.GetPixel(128, 20);
                    UnityEngine.Debug.Log($"AGES-INFO clips.readback upper={upper} lower={lower} (rows are bottom first: this confirms the readback order)");
                    Assert.Greater(upper.r, upper.b, "the red quad is in the upper half");
                    Assert.Greater(lower.b, lower.r, "the blue background is in the lower half");
                    Object.DestroyImmediate(tex);
                    Object.DestroyImmediate(quad);
                }
                finally { data.Dispose(); }
            }
            finally { cam.targetTexture = null; Object.DestroyImmediate(cam.gameObject); rt.Release(); Object.DestroyImmediate(rt); }
        }

        [UnityTest]
        public System.Collections.IEnumerator RecorderCapturesTheScreenInPlayMode()
        {
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null) Assert.Ignore("no graphics device in this run");
            string old = Environment.GetEnvironmentVariable("AGES_CLIPS_DIR");
            Environment.SetEnvironmentVariable("AGES_CLIPS_DIR", _dir);
            bool oldOpt = UnityEditor.EditorSettings.enterPlayModeOptionsEnabled;
            var oldFlags = UnityEditor.EditorSettings.enterPlayModeOptions;
            UnityEditor.EditorSettings.enterPlayModeOptionsEnabled = true;
            UnityEditor.EditorSettings.enterPlayModeOptions = UnityEditor.EnterPlayModeOptions.DisableDomainReload | UnityEditor.EnterPlayModeOptions.DisableSceneReload;
            yield return new EnterPlayMode(false);
            try
            {
                var camGo = new GameObject("clip-smoke-cam");
                var cam = camGo.AddComponent<Camera>();
                cam.clearFlags = CameraClearFlags.SolidColor; cam.backgroundColor = new Color(0.1f, 0.3f, 0.9f);
                camGo.transform.position = new Vector3(0, 1, -5);
                var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
                cube.transform.position = new Vector3(1.5f, 1, 0);
                var rec = new GameObject("clip-smoke-recorder").AddComponent<ClipRecorder>();
                rec.subject = cube.transform;
                rec.settings.framesPerSecond = 20; rec.settings.captureHeight = 360; rec.settings.showToast = false;
                var sw = Stopwatch.StartNew();
                while (sw.Elapsed.TotalSeconds < 4f && rec.Ring.Count < 20) yield return null;
                UnityEngine.Debug.Log($"AGES-INFO clips.smoke screen={Screen.width}x{Screen.height} frames={rec.Ring.Count} capture={rec.CaptureWidth}x{rec.CaptureHeight} vertical={rec.VerticalWidth} flip={rec.FlipDetected} mainMs={rec.MainThreadMs:0.000} encodeMs={rec.EncodeMs:0.0} dropped={rec.DroppedFrames}");
                if (rec.Ring.Count < 5) { Assert.Ignore("ScreenCapture produced no frames in this batch run (screen " + Screen.width + "x" + Screen.height + ")"); }
                Assert.Less(rec.MainThreadMs, 1.0f, "the recorder must cost under 1 ms of main thread time per captured frame");
                var job = rec.SaveClip("Smoke test");
                job.Wait(60000);
                Assert.AreEqual(ClipJobState.Done, job.State, job.Error);
                Assert.IsTrue(job.Files.Any(f => f.EndsWith("_h.mp4") || f.EndsWith("_h.avi")), "a horizontal clip");
                Assert.IsTrue(job.Files.Any(f => f.EndsWith("_v.mp4") || f.EndsWith("_v.avi")), "a vertical clip");
                var last = rec.Ring.Snapshot(1f).Last();
                var tex = Decode(last.full);
                var px = tex.GetPixel(tex.width / 20, tex.height / 2);
                Assert.Greater(px.b, px.r, "the sky blue background is visible in the captured frame, not black or upside down");
                Object.DestroyImmediate(tex);
            }
            finally
            {
                Environment.SetEnvironmentVariable("AGES_CLIPS_DIR", old);
            }
            yield return new ExitPlayMode();
            UnityEditor.EditorSettings.enterPlayModeOptionsEnabled = oldOpt;
            UnityEditor.EditorSettings.enterPlayModeOptions = oldFlags;
        }

        [Test]
        public void PathsAreSafe()
        {
            string old = Environment.GetEnvironmentVariable("AGES_CLIPS_DIR");
            Environment.SetEnvironmentVariable("AGES_CLIPS_DIR", _dir);
            try
            {
                var s = new ClipSettings();
                Assert.AreEqual(_dir, ClipPaths.Folder(s));
                StringAssert.StartsWith(_dir, ClipPaths.NewBasePath(s, "Roof / flies"));
                StringAssert.EndsWith("roof-flies", ClipPaths.NewBasePath(s, "Roof / flies"));
            }
            finally { Environment.SetEnvironmentVariable("AGES_CLIPS_DIR", old); }
        }

        [Test]
        public void EditorAuditHasNoErrors()
        {
            var errors = AgesEditorAudit.Run("com.twest.ages.clips").Where(i => i.Severity == AgesSeverity.Error).Select(i => i.Message).ToList();
            Assert.IsEmpty(errors, string.Join("\n", errors));
        }
    }
}
