// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Move.EditorTools
{
    [CustomEditor(typeof(AgesMotionWorld))]
    [CanEditMultipleObjects]
    sealed class MotionWorldEditor : AgesInspector
    {
        StatsPanel _live;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            if (!EditorApplication.isPlaying) return;
            var live = new AgesSection("Live", "move-world-live");
            _live = new StatsPanel();
            live.Add(_live);
            live.Add(new Button(() => MotionDebuggerWindow.Open()) { text = "Open Motion Debugger" });
            body.Add(live);
            body.schedule.Execute(() =>
            {
                var w = target as AgesMotionWorld;
                if (w == null) return;
                _live.Set("Characters", w.Motors.Count.ToString());
                _live.Set("Tick", w.Tick.ToString());
                _live.Set("Host batches", $"{w.LastBatches} (avg {w.AverageBatches:F2}, max {w.MaxBatches})");
                _live.Set("Over budget", w.BudgetExceededTotal.ToString(), w.BudgetExceededTotal == 0 ? AgesStatus.Ok : AgesStatus.Warn);
            }).Every(200);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var w = (AgesMotionWorld)target;
            if (w.queryLayers.value == 0) yield return AgesIssue.Error("No query layers: characters fall through everything.", w)
                .WithFix("Use the default physics layers", () => AgesUndo.Modify(w, "Set query layers", () => w.queryLayers = Physics.DefaultRaycastLayers));
            if (w.maxQueryRounds < 8) yield return AgesIssue.Warning("Stairs often need more than a few rounds; 16 is the default.", w)
                .WithFix("Set to 16", () => AgesUndo.Modify(w, "Set query rounds", () => w.maxQueryRounds = 16));
        }
    }

    [CustomEditor(typeof(AgesMotionBody))]
    [CanEditMultipleObjects]
    sealed class MotionBodyEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var label = new Label("Characters standing on these colliders move with this object. Move it from FixedUpdate.");
            label.AddToClassList("ages-muted");
            label.AddToClassList("ages-wrap-text");
            body.Add(label);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var b = (AgesMotionBody)target;
            if (b.GetComponentInChildren<Collider>() == null)
                yield return AgesIssue.Error("No collider here or below: nothing can stand on it.", b).WithFix("Add a box collider", () =>
                    Undo.AddComponent<BoxCollider>(b.gameObject));
            var body = b.GetComponent<Rigidbody>();
            if (body != null && !body.isKinematic)
                yield return AgesIssue.Warning("A moving base should be kinematic and moved by script.", body).WithFix("Make kinematic", () =>
                {
                    AgesUndo.Record(body, "Make Kinematic");
                    body.isKinematic = true;
                    AgesUndo.Changed(body);
                });
        }
    }

    [CustomEditor(typeof(AgesMotionSurface))]
    [CanEditMultipleObjects]
    sealed class MotionSurfaceEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (AgesMotionSurface)target;
            if (s.GetComponentInChildren<Collider>() == null)
                yield return AgesIssue.Warning("No collider here or below: the overrides apply to nothing. Add a Collider to this object or a child.", s);
        }
    }

    [CustomEditor(typeof(AgesRootMotionRelay))]
    [CanEditMultipleObjects]
    sealed class RootMotionRelayEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var r = (AgesRootMotionRelay)target;
            if (r.motor == null) yield return AgesIssue.Error("No motor to give the root motion to: assign the Character Motor.", r).At("motor")
                    .WithFix("Use the motor above", () => AgesUndo.Modify(r, "Assign motor", () => r.motor = r.GetComponentInParent<AgesCharacterMotor>()));
        }
    }
}
