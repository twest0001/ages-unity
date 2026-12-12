// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Cameras.Editor
{
    /// <summary>Default content for the Create fixes of the camera inspectors.</summary>
    static class AgesCameraEditorDefaults
    {
        /// <summary>A saved camera set with one empty rig, so a subject that uses it has something to activate.</summary>
        public static AgesCameraSet NewCameraSet() =>
            AgesFixes.CreateAsset<AgesCameraSet>("Camera", "Camera Set", set => set.rigs.Add(new RigData()));
    }

    /// <summary>The subject of a camera rig: set, brain, pivot and framing targets, with a pivot handle in the Scene view.</summary>
    [CustomEditor(typeof(AgesCameraSubject)), CanEditMultipleObjects]
    public sealed class AgesCameraSubjectInspector : AgesInspector
    {
        const int MaxTags = 4, MaxTargets = 8;

        protected override void BuildBody(VisualElement body)
        {
            var wiring = new AgesSection("Wiring", "ages.camera.subject.wiring");
            wiring.Add(Field("brain"));
            wiring.Add(Field("set"));
            wiring.Add(Field("priority"));
            body.Add(wiring);

            var framing = new AgesSection("Framing", "ages.camera.subject.framing");
            framing.Add(Field("pivotOffset"));
            framing.Add(Field("targets"));
            framing.Add(Field("tags"));
            body.Add(framing);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            var teleport = new Button(() => { foreach (var t in targets) if (t is AgesCameraSubject s) s.Teleport(); })
                { text = "Teleport (cut to subject)", tooltip = "Play mode: cut the camera to this subject without blending" };
            teleport.SetEnabled(Application.isPlaying);
            row.Add(teleport);
            var ping = new Button(() => { var s = (AgesCameraSubject)target; if (s.set) EditorGUIUtility.PingObject(s.set); })
                { text = "Ping set" };
            row.Add(ping);
            body.Add(row);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (AgesCameraSubject)target;
            if (!s.set)
                yield return AgesIssue.Warning("No camera set assigned: the subject has no rigs to activate.", s).At("set")
                    .WithFix("Create camera set", () => AgesFixes.Assign(s, "set", AgesCameraEditorDefaults.NewCameraSet()));
            if (!s.brain)
            {
                var brain = Object.FindAnyObjectByType<AgesCameraBrain>();
                var issue = AgesIssue.Warning("No camera brain assigned: nothing drives this subject.", s).At("brain");
                issue = issue.WithAssignOrCreateInScene<AgesCameraBrain>(s, "brain");
                yield return issue;
            }
            if (s.tags != null && s.tags.Count > MaxTags)
                yield return AgesIssue.Error($"{s.tags.Count} tags: only the first {MaxTags} are used.", s).At("tags")
                    .WithFix("Trim to " + MaxTags, () => AgesUndo.Modify(s, "Trim camera tags", () => s.tags.RemoveRange(MaxTags, s.tags.Count - MaxTags)));
            if (s.targets != null && s.targets.Count > MaxTargets)
                yield return AgesIssue.Error($"{s.targets.Count} framing targets: only the first {MaxTargets} are used.", s).At("targets")
                    .WithFix("Trim to " + MaxTargets, () => AgesUndo.Modify(s, "Trim camera targets", () => s.targets.RemoveRange(MaxTargets, s.targets.Count - MaxTargets)));
            if (s.targets != null)
                for (int i = 0; i < s.targets.Count; i++)
                    if (!s.targets[i].transform)
                        yield return AgesIssue.Warning($"Framing target {i} has no transform: assign one or remove the target.", s).At("targets")
                            .WithFix("Remove targets without a transform", () => AgesUndo.Modify(s, "Remove empty targets", () => s.targets.RemoveAll(t => !t.transform)));
        }

        void OnSceneGUI()
        {
            var s = target as AgesCameraSubject;
            if (!s) return;
            EditorGUI.BeginChangeCheck();
            var world = Handles.PositionHandle(s.PivotPosition, Quaternion.identity);
            Handles.Label(s.PivotPosition, "Camera pivot");
            if (EditorGUI.EndChangeCheck())
            {
                Undo.RecordObject(s, "Move camera pivot");
                s.pivotOffset = s.transform.InverseTransformPoint(world);
                EditorUtility.SetDirty(s);
            }
            if (s.targets == null) return;
            Handles.color = new Color(0.3f, 0.8f, 1f, 0.8f);
            foreach (var t in s.targets)
                if (t.transform) Handles.DrawWireDisc(t.transform.position, Vector3.up, Mathf.Max(0.05f, t.radius));
        }
    }

    /// <summary>The camera's brain: seed and live controls.</summary>
    [CustomEditor(typeof(AgesCameraBrain)), CanEditMultipleObjects]
    public sealed class AgesCameraBrainInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("seed"));
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            var cut = new Button(() => { foreach (var t in targets) if (t is AgesCameraBrain b) b.RequestCut(); }) { text = "Request cut" };
            var off = new Button(() => { foreach (var t in targets) if (t is AgesCameraBrain b) b.DeactivateRig(); }) { text = "Deactivate rig" };
            cut.SetEnabled(Application.isPlaying);
            off.SetEnabled(Application.isPlaying);
            row.Add(cut);
            row.Add(off);
            body.Add(row);
            body.Add(new Label("Cut and deactivate act on the running world, so they are available in Play mode.") { name = "hint" });
            body[body.childCount - 1].AddToClassList("ages-muted");
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var b = (AgesCameraBrain)target;
            if (!Object.FindAnyObjectByType<AgesCameraSubject>())
                yield return AgesIssue.Info("No camera subject in the scene: add one to give this brain something to follow.", b);
        }
    }

    /// <summary>Feeds look and move into a brain, from input actions or from your own script.</summary>
    [CustomEditor(typeof(AgesCameraInput)), CanEditMultipleObjects]
    public sealed class AgesCameraInputInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var i = (AgesCameraInput)target;
            if (!i.brain)
            {
                var local = i.GetComponent<AgesCameraBrain>() ?? Object.FindAnyObjectByType<AgesCameraBrain>();
                var issue = AgesIssue.Warning("No camera brain assigned: look and move input goes nowhere.", i).At("brain");
                if (local) issue = issue.WithFix("Use " + local.name, () => AgesUndo.Modify(i, "Assign camera brain", () => i.brain = local));
                else issue = issue.WithAssignOrCreateInScene<AgesCameraBrain>(i, "brain");
                yield return issue;
            }
        }
    }

    /// <summary>A shake source with distance falloff; the radii are drawn in the Scene view and can be dragged.</summary>
    [CustomEditor(typeof(AgesCameraShakeEmitter)), CanEditMultipleObjects]
    public sealed class AgesCameraShakeEmitterInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var e = (AgesCameraShakeEmitter)target;
            if (!e.set) yield return AgesIssue.Warning("No camera set assigned: the shake is looked up by name in a set.", e).At("set")
                .WithFix("Create camera set", () => AgesFixes.Assign(e, "set", AgesCameraEditorDefaults.NewCameraSet()));
            if (string.IsNullOrEmpty(e.shake)) yield return AgesIssue.Warning("Shake name is empty: type the name of the shake to play when the camera set is triggered.", e).At("shake");
            if (e.innerRadius > e.outerRadius)
                yield return AgesIssue.Error("Inner radius is larger than outer radius.", e).At("innerRadius")
                    .WithFix("Set inner to outer", () => AgesUndo.Modify(e, "Fix shake radii", () => e.innerRadius = e.outerRadius));
        }

        void OnSceneGUI()
        {
            var e = target as AgesCameraShakeEmitter;
            if (!e) return;
            var p = e.transform.position;
            Handles.color = new Color(1f, 0.6f, 0.2f, 0.9f);
            EditorGUI.BeginChangeCheck();
            float inner = Handles.RadiusHandle(Quaternion.identity, p, e.innerRadius);
            Handles.color = new Color(1f, 0.6f, 0.2f, 0.4f);
            float outer = Handles.RadiusHandle(Quaternion.identity, p, e.outerRadius);
            if (EditorGUI.EndChangeCheck())
            {
                Undo.RecordObject(e, "Edit shake radii");
                e.innerRadius = Mathf.Max(0f, inner);
                e.outerRadius = Mathf.Max(e.innerRadius, outer);
                EditorUtility.SetDirty(e);
            }
        }
    }
}
