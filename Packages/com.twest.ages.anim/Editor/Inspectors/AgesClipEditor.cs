// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.Anim;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Anim.EditorTools
{
    [CustomEditor(typeof(AgesClip))]
    [CanEditMultipleObjects]
    public sealed class AgesClipEditor : CookedAssetEditor
    {
        TimelineStrip _timeline;

        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("source", "Animation Clip"));
            body.Add(Field("skeleton"));
            body.Add(Field("rootMotion", "Root Motion"));
            body.Add(Field("rootMotionBone", "Root Motion Bone"));

            var windows = new AgesSection("Windows and markers", "anim.clip.windows");
            _timeline = new TimelineStrip { Interactive = true };
            windows.Add(_timeline);
            var add = new VisualElement();
            add.AddToClassList("ages-row");
            add.Add(AddButton("+ Sync", AgesWindowKind.Sync, "left_foot"));
            add.Add(AddButton("+ Warp", AgesWindowKind.Warp, "target"));
            add.Add(AddButton("+ Window", AgesWindowKind.Window, "window"));
            add.Add(AddButton("+ MM block", AgesWindowKind.MotionMatchingBlock, ""));
            add.Add(AddButton("+ MM exclude", AgesWindowKind.MotionMatchingExclude, ""));
            windows.Add(add);
            var list = new PropertyField(serializedObject.FindProperty("windows"), "Windows");
            list.Bind(serializedObject);
            windows.Add(list);
            body.Add(windows);

            var advanced = new AgesSection("Advanced", "anim.clip.advanced", false);
            advanced.Add(Field("sampleRate", "Sample rate (fps, 0 = clip's)"));
            advanced.Add(Field("compression"));
            advanced.Add(Field("maxError", "Max error (m)"));
            advanced.Add(Field("shellDistance", "Shell distance (m)"));
            body.Add(advanced);

            body.TrackSerializedObjectValue(serializedObject, _ => DrawTimeline());
            DrawTimeline();
        }

        Button AddButton(string text, AgesWindowKind kind, string name) => new Button(() =>
        {
            var clip = (AgesClip)target;
            float at = (float)_timeline.Time;
            AgesUndo.Record(clip, "Add Clip Window");
            clip.windows.Add(new AgesClipWindow
            {
                kind = kind, name = name, start = at,
                end = kind == AgesWindowKind.Sync ? at : Mathf.Min(at + 0.25f, Length(clip)),
                warpFlags = AgesClipWindow.DefaultWarpFlags, rotationTimeMultiplier = 1,
            });
            AgesUndo.Changed(clip);
            serializedObject.Update();
            DrawTimeline();
        }) { text = text, tooltip = "Add at the timeline's playhead" };

        static float Length(AgesClip c) => c.source != null ? c.source.length : Mathf.Max(c.Duration, 1f);

        void DrawTimeline()
        {
            if (_timeline == null || target == null) return;
            var clip = (AgesClip)target;
            _timeline.SetRange(0, Length(clip));
            _timeline.SetRanges(clip.windows.Where(w => w.end > w.start).Select(w => new TimelineStrip.Range
            {
                Start = w.start, End = w.end,
                Label = string.IsNullOrEmpty(w.name) ? w.kind.ToString() : w.name,
            }));
            var markers = clip.windows.Where(w => w.end <= w.start)
                .Select(w => new TimelineStrip.Marker { Time = w.start, Label = w.name, Color = (int)w.kind % 3 }).ToList();
            if (clip.source != null)
                markers.AddRange(AnimationUtility.GetAnimationEvents(clip.source)
                    .Select(e => new TimelineStrip.Marker { Time = e.time, Label = e.functionName, Color = 2 }));
            _timeline.SetMarkers(markers);
        }

        protected override IEnumerable<AgesIssue> Problems(AgesCookedAsset asset)
        {
            var c = (AgesClip)asset;
            if (c.source == null) yield return AgesIssue.Error("Drop an AnimationClip into Animation Clip.", c).At("source");
            else if (c.source.legacy) yield return AgesIssue.Error("Legacy clips are not supported.", c.source).At("source");
            if (c.skeleton == null) yield return AgesIssue.Error("Choose the Skeleton this clip plays on.", c).WithAssignOrCreateAsset<AgesSkeleton>(c, "skeleton");
            if (c.source == null) yield break;
            for (int i = 0; i < c.windows.Count; i++)
            {
                var w = c.windows[i];
                if (w.start < 0 || w.end > c.source.length + 1e-4f || w.end < w.start)
                {
                    int at = i;
                    yield return AgesIssue.Error($"Window {i} ({w.kind}) is outside the clip (0 – {c.source.length:F2} s).", c)
                        .WithFix("Clamp", () =>
                        {
                            AgesUndo.Record(c, "Clamp Clip Window");
                            var x = c.windows[at];
                            x.start = Mathf.Clamp(x.start, 0, c.source.length);
                            x.end = Mathf.Clamp(x.end, x.start, c.source.length);
                            c.windows[at] = x;
                            AgesUndo.Changed(c);
                            serializedObject.Update();
                            Revalidate();
                        });
                }
                if (w.kind == AgesWindowKind.Warp && string.IsNullOrEmpty(w.name))
                    yield return AgesIssue.Error($"Warp window {i} needs a target name: type the name of the warp target in that window, or remove the window.", c);
            }
        }
    }
}
