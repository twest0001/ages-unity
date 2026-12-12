// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.EditorKit;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Replay.Editor
{
    /// <summary>A component the recorder can take objects from, offered as a one-click fix.</summary>
    public interface IReplaySourceChoice
    {
        string Label { get; }
        Type Component { get; }
    }

    sealed class RecordableSourceChoice : IReplaySourceChoice
    {
        public string Label => "Add recordable source";
        public Type Component => typeof(ReplayRecordableSource);
    }

    [CustomEditor(typeof(ReplayRecorderSettings))]
    [CanEditMultipleObjects]
    public sealed class ReplayRecorderSettingsInspector : AgesInspector
    {
        const string ObjectsPref = "Ages.Replay.EstimateObjects";

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var objects = new IntegerField("Estimate for objects") { value = EditorPrefs.GetInt(ObjectsPref, 50) };
            objects.tooltip = "Only for the estimate below; not saved in the asset";
            var result = new Label();
            result.AddToClassList("ages-muted");
            result.style.whiteSpace = WhiteSpace.Normal;
            body.Add(objects);
            body.Add(result);
            void Update()
            {
                var s = (ReplayRecorderSettings)target;
                result.text = $"≈ {EstimateMegabytesPerMinute(s, objects.value):0.0} MB per minute (rough: every object moving every tick)";
            }
            objects.RegisterValueChangedCallback(e => { EditorPrefs.SetInt(ObjectsPref, e.newValue); Update(); });
            body.TrackSerializedObjectValue(serializedObject, _ => Update());
            Update();
        }

        /// <summary>About 12 bytes per moving object and tick after delta coding, plus keyframes of 60 bytes per object.</summary>
        public static double EstimateMegabytesPerMinute(ReplayRecorderSettings s, int objects)
        {
            double rate = Math.Max(1.0, s.tickRate / (double)Math.Max(1, s.recordEveryNTicks));
            double perSecond = objects * (rate * 12 + 60 / Math.Max(0.5, s.keyframeInterval));
            return perSecond * 60 / 1e6;
        }
    }

    [CustomEditor(typeof(ReplayPlayerSettings))]
    [CanEditMultipleObjects]
    public sealed class ReplayPlayerSettingsInspector : AgesInspector { }

    [CustomEditor(typeof(ReplayRecorder))]
    [CanEditMultipleObjects]
    public sealed class ReplayRecorderInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var recorder = (ReplayRecorder)target;
            var preview = new Label();
            preview.AddToClassList("ages-muted");
            preview.AddToClassList("ages-ellipsis");
            body.Add(preview);

            var chip = new StatusChip();
            var stats = new StatsPanel();
            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.AddToClassList("ages-wrap");
            var start = new Button(() => recorder.StartRecording()) { text = "Start" };
            var stop = new Button(() => recorder.StopRecording()) { text = "Stop" };
            var mark = new Button(() => recorder.SetMarker("Marker", "editor")) { text = "Mark" };
            var seconds = new FloatField { value = 30 };
            seconds.style.width = 50;
            var save = new Button(() =>
            {
                var path = recorder.SaveClip(seconds.value, "Replays/{name}_clip_{date}.agrp");
                Debug.Log($"[ages:replay] saved clip {path}", recorder);
            }) { text = "Save clip", tooltip = "The last seconds (needs ring seconds in the settings)" };
            foreach (var e in new VisualElement[] { start, stop, mark, save, seconds }) buttons.Add(e);
            body.Add(chip);
            body.Add(buttons);
            body.Add(stats);

            void Update()
            {
                if (recorder == null) return;
                bool playing = Application.isPlaying;
                preview.text = preview.tooltip = "Next file: " +
                    (recorder.IsRecording && recorder.FilePath != null ? recorder.FilePath
                        : ReplayRecorder.ExpandPath(recorder.outputPath, recorder.name));
                chip.Set(recorder.IsRecording ? AgesStatus.Ok : AgesStatus.Off,
                         recorder.IsRecording ? "recording" : playing ? "stopped" : "records in Play mode");
                start.SetEnabled(playing && !recorder.IsRecording);
                stop.SetEnabled(recorder.IsRecording);
                mark.SetEnabled(recorder.IsRecording);
                save.SetEnabled(recorder.IsRecording);
                stats.style.display = recorder.IsRecording ? DisplayStyle.Flex : DisplayStyle.None;
                if (!recorder.IsRecording) return;
                var s = recorder.Native.Stats();
                stats.Set("Elapsed", ReplayEditorCommon.Clock(recorder.Time));
                stats.Set("Size", ReplayEditorCommon.Bytes(s.file_bytes));
                stats.Set("Frames", recorder.FramesRecorded.ToString());
                stats.Set("Keyframes", s.keyframe_count.ToString());
                stats.Set("Writer queue", recorder.FileWriter != null ? recorder.FileWriter.QueuedOps + " ops" : "memory only");
            }
            body.schedule.Execute(Update).Every(200);
            Update();
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var recorder = (ReplayRecorder)target;
            if (!recorder.GetComponents<MonoBehaviour>().OfType<IReplaySource>().Any())
            {
                foreach (var type in TypeCache.GetTypesDerivedFrom<IReplaySourceChoice>().OrderBy(t => t.Name))
                {
                    var choice = (IReplaySourceChoice)Activator.CreateInstance(type);
                    yield return AgesIssue.Warning("The recorder has no source on this object, so it records only events and markers.", recorder)
                        .WithFix(choice.Label, () => Undo.AddComponent(recorder.gameObject, choice.Component));
                }
            }
            if (recorder.settings == null)
                yield return AgesIssue.Info("No settings asset: defaults are used.", recorder).WithCreateDefault(recorder, "settings", "Create settings asset");
        }
    }

    [CustomEditor(typeof(ReplayPlayer))]
    public sealed class ReplayPlayerInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var player = (ReplayPlayer)target;
            if (!Application.isPlaying) return;
            var bar = new VisualElement();
            var view = new ReplayTimelineView(bar, player);
            view.Root.style.position = Position.Relative;
            view.Root.style.left = view.Root.style.right = view.Root.style.bottom = 0;
            foreach (var e in view.Root.Query<VisualElement>().ToList()) e.style.fontSize = 12;
            var timeline = new TimelineStrip();
            timeline.TimeChanged += t => { if (player != null && player.HasSource) player.Seek(t); };
            body.Add(timeline);
            body.Add(bar);
            body.schedule.Execute(() =>
            {
                if (player == null) return;
                view.Refresh();
                if (!player.HasSource) return;
                timeline.SetRange(player.StartTime, player.StartTime + Math.Max(0.001, player.Duration));
                timeline.SetKeys(player.KeyframeTimes);
                timeline.SetMarkers(player.Markers.Select(m => new TimelineStrip.Marker { Time = m.Start, Label = m.Name }));
                timeline.Time = player.Time;
            }).Every(100);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var player = (ReplayPlayer)target;
            if (player.catalog == null)
            {
                var found = ReplayEditorCommon.FindCatalog();
                var issue = AgesIssue.Warning("No proxy catalog: every object is shown as a capsule.", player);
                if (found != null)
                    issue.WithFix($"Use {found.name}", () => AgesUndo.Modify(player, "Set replay catalog", () => player.catalog = found));
                else
                    issue.WithCreateDefault(player, "catalog", "Create catalog");
                yield return issue;
            }
        }
    }

    [CustomEditor(typeof(ReplayRecordable))]
    public sealed class ReplayRecordableInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var recordable = (ReplayRecordable)target;
            Button add = null;
            add = new Button(() => AgesDropdown.Show(add, "Record a value", Candidates(recordable), o =>
            {
                var binding = (ReplayChannelBinding)o;
                AgesUndo.Modify(recordable, "Add replay binding", () => recordable.bindings.Add(binding));
                serializedObject.Update();
                Revalidate();
            })) { text = "Add value ▾", tooltip = "Pick a field or property to record" };
            body.Add(add);
        }

        static IEnumerable<AgesDropdown.Entry> Candidates(ReplayRecordable recordable)
        {
            foreach (var component in recordable.GetComponents<Component>())
            {
                if (component == null || component is Transform || component is ReplayRecordable) continue;
                var type = component.GetType();
                const BindingFlags F = BindingFlags.Instance | BindingFlags.Public;
                var members = type.GetFields(F).Select(f => (f.Name, f.FieldType, f.DeclaringType))
                    .Concat(type.GetProperties(F)
                        .Where(p => p.CanRead && p.CanWrite && p.GetIndexParameters().Length == 0 &&
                                    p.GetCustomAttribute<ObsoleteAttribute>() == null)
                        .Select(p => (p.Name, p.PropertyType, p.DeclaringType)));
                foreach (var (name, valueType, declaring) in members.OrderBy(m => m.Name))
                {
                    if (declaring == typeof(Object) || declaring == typeof(Component) || !UnsafeUtility.IsUnmanaged(valueType)) continue;
                    yield return new AgesDropdown.Entry
                    {
                        Path = $"{type.Name}/{name} ({valueType.Name})",
                        Payload = new ReplayChannelBinding { target = component, member = name },
                    };
                }
            }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var recordable = (ReplayRecordable)target;
            for (int i = 0; i < recordable.bindings.Count; i++)
            {
                int index = i;
                var reason = ReplayValueAccessor.Check(recordable.bindings[i], out _);
                if (reason != null)
                    yield return AgesIssue.Error($"Value {i + 1}: {reason}.", recordable)
                        .WithFix("Remove", () => AgesUndo.Modify(recordable, "Remove replay binding", () => recordable.bindings.RemoveAt(index)));
            }
        }
    }

    [CustomEditor(typeof(ReplayRecordableSource))]
    public sealed class ReplayRecordableSourceInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(new HelpBox("Records every enabled Replay Recordable in the loaded scenes.", HelpBoxMessageType.Info));
        }
    }

    [CustomEditor(typeof(ReplayProxy))]
    public sealed class ReplayProxyInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var proxy = (ReplayProxy)target;
            var stats = new StatsPanel();
            body.Add(stats);
            void Update()
            {
                if (proxy == null) return;
                if (proxy.PlayedBy == null)
                {
                    stats.Set("State", "A playback stand-in; values appear while a player drives it.");
                    return;
                }
                stats.Set("State", "driven by " + proxy.PlayedBy.name);
                stats.Set("Key", proxy.Key.ToString("x"));
                stats.Set("Class", $"{proxy.ClassName} ({proxy.ClassKey:x16})");
                stats.Set("Owner", proxy.Owner.ToString());
                stats.Set("Parent", proxy.ParentKey == 0 ? "none" : proxy.ParentKey.ToString("x"));
            }
            body.schedule.Execute(Update).Every(250);
            Update();
        }
    }

    [CustomEditor(typeof(ReplayTransformReceiver))]
    [CanEditMultipleObjects]
    public sealed class ReplayTransformReceiverInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var receiver = (ReplayTransformReceiver)target;
            if (receiver.animator == null)
                yield return AgesIssue.Info("No animator: only the Velocity property is updated.", receiver);
        }
    }

    [CustomEditor(typeof(ReplaySpectatorCamera))]
    public sealed class ReplaySpectatorCameraInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var camera = (ReplaySpectatorCamera)target;
            if (camera.player == null)
                yield return AgesIssue.Warning("No player assigned.", camera).WithAssignOrCreateInScene<ReplayPlayer>(camera, "player");
        }
    }

    [CustomEditor(typeof(ReplayTimelineUI))]
    public sealed class ReplayTimelineUIInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var ui = (ReplayTimelineUI)target;
            if (ui.player == null)
                yield return AgesIssue.Warning("No player assigned: the bar stays disabled.", ui).WithAssignOrCreateInScene<ReplayPlayer>(ui, "player");
        }
    }

    [CustomEditor(typeof(KillCam))]
    public sealed class KillCamInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var kill = (KillCam)target;
            if (kill.recorder == null)
                yield return AgesIssue.Error("No recorder assigned.", kill).WithAssignOrCreateInScene<ReplayRecorder>(kill, "recorder");
            else
            {
                var s = kill.recorder.settings;
                if (s == null || s.storage != ReplayStorage.MemoryRing && s.ringSeconds <= 0)
                {
                    var issue = AgesIssue.Error("The recorder keeps no window in memory. Give its settings ring seconds.", kill.recorder);
                    if (s != null)
                        issue = issue.WithFix("Keep seconds in memory", () => AgesUndo.Modify(s, "Raise ring seconds",
                            () => s.ringSeconds = Mathf.Ceil((kill.seconds + kill.tail) * 1.5f)));
                    yield return issue;
                }
                else if (s.ringSeconds < kill.seconds + kill.tail)
                    yield return AgesIssue.Warning($"The recorder keeps {s.ringSeconds:0.#} s, less than the {kill.seconds + kill.tail:0.#} s shown.", s)
                        .WithFix("Keep more", () => AgesUndo.Modify(s, "Raise ring seconds",
                            () => s.ringSeconds = Mathf.Ceil((kill.seconds + kill.tail) * 1.5f)));
            }
            if (kill.killCamera == null) yield return AgesIssue.Error("No kill camera assigned: assign the replay camera that shows the kill.", kill).WithAssignOrCreateInScene<Camera>(kill, "killCamera");
            if (kill.catalog == null) yield return AgesIssue.Warning("No proxy catalog: objects show as capsules.", kill).WithAssignOrCreateAsset<ReplayProxyCatalog>(kill, "catalog", null);
        }
    }
}
