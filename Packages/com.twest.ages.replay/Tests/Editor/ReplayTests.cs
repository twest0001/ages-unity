// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Replay.Editor;
using NUnit.Framework;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Replay.Tests
{
    public unsafe class ReplayAbiTests
    {
        [Test]
        public void StructSizesMatchTheHeader()
        {
            Assert.AreEqual(24, UnsafeUtility.SizeOf<AgesReplayChannelDesc>());
            Assert.AreEqual(40, UnsafeUtility.SizeOf<AgesReplayClassDesc>());
            Assert.AreEqual(120, UnsafeUtility.SizeOf<AgesReplayRecorderDesc>());
            Assert.AreEqual(24, UnsafeUtility.SizeOf<AgesReplaySpawn>());
            Assert.AreEqual(56, UnsafeUtility.SizeOf<AgesReplayChannelWrite>());
            Assert.AreEqual(32, UnsafeUtility.SizeOf<AgesReplayEvent>());
            Assert.AreEqual(64, UnsafeUtility.SizeOf<AgesReplayMarkerDesc>());
            Assert.AreEqual(32, UnsafeUtility.SizeOf<AgesReplayWriteOp>());
            Assert.AreEqual(72, UnsafeUtility.SizeOf<AgesReplayRecorderStats>());
            Assert.AreEqual(64, UnsafeUtility.SizeOf<AgesReplayPlayerDesc>());
            Assert.AreEqual(160, UnsafeUtility.SizeOf<AgesReplayInfo>());
            Assert.AreEqual(72, UnsafeUtility.SizeOf<AgesReplayPlayerState>());
            Assert.AreEqual(40, UnsafeUtility.SizeOf<AgesReplayChange>());
            Assert.AreEqual(40, UnsafeUtility.SizeOf<AgesReplayEventOut>());
            Assert.AreEqual(8 + 40 * 8, UnsafeUtility.SizeOf<AgesReplayApi>());
        }

        [Test]
        public void LayoutBecomesChannelDescriptors()
        {
            var layout = new ReplayChannelLayout();
            layout.Add(ReplayChannel.Transform("transform"));
            layout.Add(ReplayChannel.Bytes("hp", 4, ReplayInterp.Step));
            layout.Add(ReplayChannel.VarBytes("blob", 100));
            var desc = stackalloc AgesReplayChannelDesc[3];
            layout.Fill(desc);
            Assert.AreEqual(AgesCore.NameId("hp"), desc[1].name_id);
            Assert.AreEqual(AgesReplayH.AGES_REPLAY_CHANNEL_BYTES, desc[1].kind);
            Assert.AreEqual(4u, desc[1].size);
            Assert.AreEqual(48u, desc[0].size);
            Assert.AreEqual(AgesReplayH.AGES_REPLAY_CHANNEL_VARBYTES, desc[2].kind);
            Assert.Throws<ArgumentException>(() => layout.Add(ReplayChannel.Bytes("hp", 8)), "same name id twice");
        }
    }

    sealed class FakeBackend : IReplayBackend
    {
        public readonly List<string> Calls = new List<string>();
        public ReplayPlaybackState State { get; set; } = ReplayPlaybackState.Playing;
        public double Time { get; set; } = 12;
        public double StartTime => 2;
        public double Duration => 20;
        public uint Tick => 360;
        public bool IsLive { get; set; }
        public bool IsPlaying { get; set; }
        public float Speed { get; set; } = 1;
        public bool Loop { get; set; }
        public IReadOnlyList<double> KeyframeTimes => new double[] { 2, 12 };
        public IReadOnlyList<ReplayMarker> Markers => Array.Empty<ReplayMarker>();
        public void Play() { IsPlaying = true; Calls.Add("play"); }
        public void Pause() { IsPlaying = false; Calls.Add("pause"); }
        public void Seek(double time) { Time = time; Calls.Add("seek " + time.ToString("0.##")); }
        public void JumpToLive() => Calls.Add("live");
    }

    public class ReplayTimelineTests
    {
        [Test]
        public void ControlsDriveTheBackend()
        {
            var backend = new FakeBackend();
            var view = new ReplayTimelineView(new VisualElement(), backend);
            Assert.AreEqual("Play", view.PlayPause.text);
            view.TogglePlay();
            view.TogglePlay();
            view.SeekBy(5);
            view.SeekBy(-30);
            view.SetSpeed(5);
            Assert.AreEqual(8f, backend.Speed);
            view.Scrub.ScrubTo(0.5f);
            CollectionAssert.AreEqual(new[] { "play", "pause", "seek 17", "seek 2", "seek 12" }, backend.Calls);
        }

        [Test]
        public void StateShowsInTheControls()
        {
            var backend = new FakeBackend { State = ReplayPlaybackState.Seeking, IsPlaying = true, Speed = 4, IsLive = true };
            var view = new ReplayTimelineView(new VisualElement(), backend);
            Assert.AreEqual("Pause", view.PlayPause.text);
            Assert.AreEqual("4×", view.Speed.value);
            Assert.AreNotEqual("", view.Pending.text);
            Assert.AreEqual(DisplayStyle.Flex, view.Live.style.display.value);
            StringAssert.Contains("0:10.0 / 0:20.0", view.Time.text);
            view.Backend = null;
            Assert.IsFalse(view.Root.enabledSelf);
        }
    }

    /// <summary>Records a small file through the native library.</summary>
    static class Sample
    {
        public static string Write(string path, int objects = 3, double seconds = 6, bool finalize = true)
        {
            var settings = ScriptableObject.CreateInstance<ReplayRecorderSettings>();
            settings.keyframeInterval = 1;
            settings.chunkInterval = 0.5f;
            var go = new GameObject("sample recorder");
            var recorder = go.AddComponent<ReplayRecorder>();
            recorder.settings = settings;
            var source = new Movers(objects);
            var native = new NativeRecorder(settings.ToOptions("sample"));
            var sink = new ReplayFileWriter(path);
            var classes = new ReplayClassRegistry(native);
            var writer = new ReplayFrameWriter(native, classes);
            try
            {
                source.BeginRecording(classes);
                int frames = (int)(seconds * 30);
                for (int i = 0; i <= frames; i++)
                {
                    native.BeginFrame(i / 30.0, (uint)i);
                    writer.Time = i / 30.0;
                    source.Capture(writer);
                    writer.Flush();
                    native.EndFrame();
                    if (i == 90) native.SetMarker("half", "test", "m", default, 3, 3);
                    native.DrainOps(sink);
                }
                if (finalize)
                {
                    native.FinalizeRecording();
                    native.DrainOps(sink);
                }
            }
            finally
            {
                sink.Dispose();
                writer.Dispose();
                native.Dispose();
                Object.DestroyImmediate(go);
                Object.DestroyImmediate(settings);
            }
            return path;
        }

        sealed class Movers : IReplaySource
        {
            readonly int _count;
            uint _class;
            public Movers(int count) => _count = count;

            public void BeginRecording(ReplayClassRegistry classes)
            {
                var layout = new ReplayChannelLayout();
                layout.Add(ReplayChannel.Transform("transform"));
                layout.Add(ReplayChannel.Bytes("value", 4));
                _class = classes.Register(77, "Mover", layout);
            }

            public void Capture(ReplayFrameWriter frame)
            {
                for (int i = 0; i < _count; i++)
                {
                    ulong key = (ulong)i + 1;
                    if (!frame.TryGetSlot(key, out uint slot)) slot = frame.Spawn(key, _class);
                    var t = ReplayFrameWriter.ToAges(new Vector3(i, 0, (float)frame.Time), Quaternion.identity, Vector3.one);
                    frame.WriteTransform(_class, 0, slot, t);
                    frame.Write(_class, 1, slot, (int)(frame.Time * 10) + i);
                }
            }

            public void EndRecording() { }
        }
    }

    public unsafe class ReplayFileTests
    {
        string _dir;

        [SetUp]
        public void SetUp()
        {
            _dir = Path.Combine(Path.GetTempPath(), "ages-replay-tests-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(_dir);
        }

        [TearDown]
        public void TearDown()
        {
            if (Directory.Exists(_dir)) Directory.Delete(_dir, true);
            Assert.AreEqual(0, ReplaySystem.LivePlayers, "players left alive");
            Assert.AreEqual(0, ReplaySystem.LiveRecorders, "recorders left alive");
        }

        [Test]
        public void DescribeListsHeaderClassesMarkersAndKeyframes()
        {
            var d = ReplayFile.Describe(File.ReadAllBytes(Sample.Write(Path.Combine(_dir, "a.agrp"))));
            Assert.IsTrue(d.finalized);
            Assert.AreEqual(6, d.duration, 0.05);
            Assert.AreEqual("sample", d.friendlyName);
            Assert.AreEqual("Mover", d.classes.Single().name);
            Assert.AreEqual(2, d.classes[0].channels.Length);
            Assert.AreEqual("half", d.markers.Single().name);
            Assert.GreaterOrEqual(d.keyframes.Length, 5);
        }

        [Test]
        public void BrowserRecoversATruncatedFileAndSavesAClip()
        {
            var full = File.ReadAllBytes(Sample.Write(Path.Combine(_dir, "whole.agrp"), finalize: false));
            var path = Path.Combine(_dir, "crashed.agrp");
            File.WriteAllBytes(path, full.Take(full.Length - 37).ToArray()); // torn mid-chunk
            File.SetLastWriteTime(path, DateTime.Now.AddHours(-1));
            File.Delete(Path.Combine(_dir, "whole.agrp"));

            // Not GetWindow: these tests also run without a graphics device.
            const string folderPref = "Ages.Replay.Browser.Folder"; // SetFolder saves it: put the user's back
            string folderBefore = EditorPrefs.GetString(folderPref, null);
            var window = ScriptableObject.CreateInstance<ReplayBrowserWindow>();
            try
            {
                window.BuildInto(window.rootVisualElement);
                window.SetFolder(_dir);
                window.ScanNow();
                var entry = window.Entries.Single();
                Assert.AreEqual(ReplayFileState.Crashed, entry.State);

                string recovered = window.Recover(entry);
                Assert.IsNotNull(recovered);
                var d = ReplayFile.Describe(File.ReadAllBytes(recovered));
                Assert.IsTrue(d.finalized);
                Assert.Greater(d.duration, 4.5);

                window.ScanNow();
                var fixedEntry = window.Entries.Single(e => e.Path == Path.GetFullPath(recovered));
                string clip = window.SaveClip(fixedEntry, 1, 4);
                Assert.IsNotNull(clip);
                var c = ReplayFile.Describe(File.ReadAllBytes(clip));
                Assert.IsTrue(c.finalized);
                Assert.AreEqual(3, c.duration, 0.05);
                Assert.AreEqual("Mover", c.classes.Single().name);
                Assert.AreEqual("half", c.markers.Single().name);
            }
            finally
            {
                Object.DestroyImmediate(window);
                if (string.IsNullOrEmpty(folderBefore)) EditorPrefs.DeleteKey(folderPref);
                else EditorPrefs.SetString(folderPref, folderBefore);
            }
        }

        [Test]
        public void ClipValuesMatchTheSource()
        {
            var data = File.ReadAllBytes(Sample.Write(Path.Combine(_dir, "a.agrp")));
            var clip = ReplayClip.Extract(data, 2, 4);
            using var a = Open(data);
            using var b = Open(clip);
            foreach (double t in new[] { 2.0, 2.5, 3.0, 3.9 })
            {
                a.Seek(t);
                b.Seek(t);
                Assert.IsTrue(a.TryFindSlot(2, out var sa) && b.TryFindSlot(2, out var sb), "object 2 at " + t);
                int va, vb;
                b.TryFindSlot(2, out sb);
                a.ReadValue(sa, 1, (byte*)&va, 4, out _);
                b.ReadValue(sb, 1, (byte*)&vb, 4, out _);
                Assert.AreEqual(va, vb, 1, "value at " + t);
            }
        }

        static unsafe NativePlayer Open(byte[] data)
        {
            var player = new NativePlayer(new AgesReplayPlayerDesc { source = AgesReplayH.AGES_REPLAY_SOURCE_MEMORY });
            player.SetSourceMemory(data);
            for (int i = 0; i < 8; i++) player.Advance(0);
            return player;
        }
    }

    public class ReplayProxyGeneratorTests
    {
        const string Folder = "Assets/ReplayGeneratorTest";

        [TearDown]
        public void TearDown() => AssetDatabase.DeleteAsset(Folder);

        [Test]
        public void RecordablePrefabGetsAProxyAndACatalogEntry()
        {
            AssetDatabase.CreateFolder("Assets", "ReplayGeneratorTest");
            var root = new GameObject("Fixture", typeof(Rigidbody), typeof(ReplayRecordable), typeof(ReplayRecordableSource));
            var prefab = PrefabUtility.SaveAsPrefabAsset(root, Folder + "/Fixture.prefab");
            Object.DestroyImmediate(root);
            var catalog = ScriptableObject.CreateInstance<ReplayProxyCatalog>();
            catalog.generatedFolder = Folder + "/Proxies";
            AssetDatabase.CreateAsset(catalog, Folder + "/Catalog.asset");

            ulong key = prefab.GetComponent<ReplayRecordable>().EffectiveClassKey;
            ReplayProxyGenerator.Generate(catalog, key);

            var entry = catalog.entries.Single();
            Assert.AreEqual(prefab, entry.source);
            Assert.AreEqual(PrefabAssetType.Variant, PrefabUtility.GetPrefabAssetType(entry.proxy));
            Assert.IsNotNull(entry.proxy.GetComponent<ReplayProxy>());
            Assert.IsNull(entry.proxy.GetComponent<ReplayRecordableSource>());
            Assert.IsTrue(entry.proxy.GetComponent<Rigidbody>().isKinematic);
            string first = AssetDatabase.GetAssetPath(entry.proxy);

            ReplayProxyGenerator.Generate(catalog, key);
            Assert.AreEqual(1, catalog.entries.Count, "a second run updates in place");
            Assert.AreEqual(first, AssetDatabase.GetAssetPath(catalog.entries[0].proxy));
            Assert.IsEmpty(ReplayProxyGenerator.Stale(catalog).Where(s => catalog.entries[s.index].classKey == key));
        }
    }
}
