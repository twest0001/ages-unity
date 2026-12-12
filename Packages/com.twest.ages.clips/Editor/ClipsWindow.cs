// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Clips.Editor
{
    /// <summary>Live view of the clip recorder: buffer, cost per frame, ffmpeg, last clip, save buttons.</summary>
    [AgesCapture(620, 420)]
    public sealed class ClipsWindow : AgesWindow
    {
        StatsPanel _stats;
        Label _empty;
        VisualElement _buttons;

        protected override string DocsUrl => ClipsActions.Docs;
        protected override int RefreshMs => 500;

        [MenuItem("Window/AGES/Clips/Clip Recorder", priority = 60)]
        [AgesTool(ClipsActions.Package, "Clip Recorder", Description = "Shows the clip buffer, saves clips and opens the clips folder.", Order = 10)]
        public static void Open() => GetWindow<ClipsWindow>().Show();

        protected override void BuildContent(VisualElement content)
        {
            _empty = new Label("Clips are recorded in Play mode. Add a recorder: GameObject > AGES > Clips > Clip Recorder.");
            _empty.AddToClassList("ages-empty");
            content.Add(_empty);
            _buttons = new VisualElement();
            _buttons.AddToClassList("ages-row");
            _buttons.Add(new Button(() => ClipsActions.CreateRecorder()) { text = "Add recorder", tooltip = "Add a clip recorder to the open scene." });
            _buttons.Add(new Button(() => ClipsActions.CreateReplayCamera()) { text = "Add replay camera" });
            var save = new Button(() => ClipRecorder.Instance?.SaveClip()) { text = "Save clip now", tooltip = "Play mode only." };
            save.AddToClassList("ages-primary");
            _buttons.Add(save);
            _buttons.Add(new Button(() => ClipsActions.OpenFolder(ClipRecorder.Instance?.settings)) { text = "Open folder" });
            content.Add(_buttons);
            _stats = new StatsPanel();
            content.Add(_stats);
        }

        protected override void OnRefresh()
        {
            if (_stats == null) return;
            var r = ClipRecorder.Instance != null ? ClipRecorder.Instance : Object.FindAnyObjectByType<ClipRecorder>();
            _empty.style.display = r == null ? DisplayStyle.Flex : DisplayStyle.None;
            if (r == null) return;
            var s = r.settings;
            _stats.Set("Recording", r.Recording ? "yes" : "no", r.Recording ? AgesStatus.Ok : AgesStatus.Off);
            _stats.Set("Buffer", Application.isPlaying ? $"{r.Ring.Seconds:0.0} s of {s.bufferSeconds:0} s" : "-");
            _stats.Set("Frames", Application.isPlaying ? r.Ring.Count.ToString() : "-");
            _stats.Set("Memory", Application.isPlaying ? $"{r.Ring.Bytes / 1048576f:0.0} MiB of {s.maxMemoryMiB} MiB" : "-");
            _stats.Set("Picture", r.CaptureWidth > 0 ? $"{r.CaptureWidth} x {r.CaptureHeight}, vertical {(r.VerticalAvailable ? r.VerticalWidth + " x " + r.CaptureHeight : "off")}" : "-");
            _stats.Set("Main thread", Application.isPlaying ? $"{r.MainThreadMs:0.00} ms per captured frame (target under 1 ms)" : "-", r.MainThreadMs < 1f ? AgesStatus.Ok : AgesStatus.Warn);
            _stats.Set("Encoding", Application.isPlaying ? $"{r.EncodeMs:0.0} ms on a worker thread" : "-");
            _stats.Set("Dropped frames", r.DroppedFrames.ToString());
            string ff = ClipsActions.FfmpegStatus(s);
            _stats.Set("ffmpeg", ff, ff == "not found" ? AgesStatus.Warn : AgesStatus.Ok);
            _stats.Set("Save key", s.saveKey + " (Shift for a caption)");
            _stats.Set("Folder", r.OutputFolder);
            _stats.Set("Last clip", r.LastMessage ?? "-");
        }
    }
}
