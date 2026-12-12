// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Clips.Editor
{
    [CustomEditor(typeof(ClipRecorder)), CanEditMultipleObjects]
    public sealed class ClipRecorderInspector : AgesInspector
    {
        Label _live;

        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("settings"));
            var subject = new AgesSection("Vertical crop", "clips.vertical", true);
            subject.Add(Field("subject"));
            subject.Add(Field("subjectCamera"));
            body.Add(subject);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var save = new Button(() => { foreach (var r in targets.OfType<ClipRecorder>()) r.SaveClip(); }) { text = "Save clip now", tooltip = "Play mode: save the buffered seconds as a clip." };
            save.AddToClassList("ages-primary");
            row.Add(save);
            row.Add(new Button(() => ClipsActions.OpenFolder(((ClipRecorder)target).settings)) { text = "Open folder", tooltip = "Show the folder clips are saved to." });
            row.Add(new Button(() => ClipsWindow.Open()) { text = "Clips window" });
            body.Add(row);
            _live = new Label { style = { whiteSpace = WhiteSpace.Normal } };
            _live.AddToClassList("ages-muted");
            body.Add(_live);
            body.schedule.Execute(UpdateLive).Every(500);
            UpdateLive();
        }

        void UpdateLive()
        {
            if (_live == null || target == null) return;
            var r = (ClipRecorder)target;
            _live.text = Application.isPlaying
                ? $"Buffer: {r.Ring.Seconds:0.0} s, {r.Ring.Count} frames, {r.Ring.Bytes / 1048576f:0.0} MiB. Main thread {r.MainThreadMs:0.00} ms per captured frame, encoding {r.EncodeMs:0.0} ms on a worker. {r.LastMessage}"
                : "The recorder runs in Play mode and in builds.";
        }

        protected override IEnumerable<AgesIssue> Validate(Object t)
        {
            var r = (ClipRecorder)t;
            string ffmpeg = ClipsActions.FfmpegStatus(r.settings);
            if (ffmpeg == "not found")
                yield return AgesIssue.Warning("ffmpeg was not found, so clips are saved as .avi (MJPEG) instead of MP4. Install ffmpeg or set its path in Settings > Ffmpeg Path.", r)
                    .WithFix("Get ffmpeg", () => Application.OpenURL("https://ffmpeg.org/download.html"));
            if (r.settings.recordVertical && r.subject == null)
            {
                var issue = AgesIssue.Info("No subject is set: the vertical crop stays in the middle of the screen.", r);
                var player = GameObject.FindWithTag("Player");
                if (player != null) issue.WithFix("Use the Player object", () => AgesUndo.Modify(r, "Set clip subject", () => r.subject = player.transform));
                yield return issue;
            }
            if (r.settings.captureHeight * r.settings.framesPerSecond * r.settings.bufferSeconds > 720f * 30f * 60f)
                yield return AgesIssue.Warning("This capture size and length need a lot of memory; the buffer will be shorter than the setting once it hits the memory limit.", r);
        }
    }

    [CustomEditor(typeof(ReplayCamera)), CanEditMultipleObjects]
    public sealed class ReplayCameraInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object t)
        {
            var c = (ReplayCamera)t;
            if (c.cameraToUse == null && c.GetComponent<Camera>() == null)
                yield return AgesIssue.Info("A camera is added when the game starts. Add one now to see its field of view and clip planes.", c)
                    .WithFix("Add camera", () => { var cam = Undo.AddComponent<Camera>(c.gameObject); cam.enabled = false; });
            if (c.GetComponent<Camera>() is Camera own && own.enabled)
                yield return AgesIssue.Warning("This camera is on while the replay camera is off, so it competes with the main camera.", c)
                    .WithFix("Turn the camera off", () => { Undo.RecordObject(own, "Turn camera off"); own.enabled = false; });
        }
    }
}
