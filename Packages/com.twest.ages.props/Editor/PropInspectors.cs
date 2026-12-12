// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Props.Editor
{
    /// <summary>Inspector of a prop tag: material and size with the weight they give, wind and break flags, a funny name.</summary>
    [CustomEditor(typeof(PropTag)), CanEditMultipleObjects]
    public sealed class PropTagInspector : AgesInspector
    {
        Label _info;

        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("displayName"));
            body.Add(Field("material"));
            body.Add(Field("measureFromRenderers"));
            body.Add(Field("sizeClass"));
            body.Add(Field("overrideMass"));
            body.Add(Field("massKg"));
            body.Add(Field("fixedInPlace"));
            body.Add(Field("windLiftable"));
            body.Add(Field("breakable"));
            _info = new Label();
            _info.AddToClassList("ages-muted");
            _info.style.whiteSpace = WhiteSpace.Normal;
            body.Add(_info);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() => Each(t => PropBatch.ApplyPhysicsWithUndo(t), "Apply prop physics")) { text = "Apply physics", tooltip = "Set the Rigidbody mass and collider material, and add or enable the wind and break components." });
            row.Add(new Button(() => Each(Guess, "Guess prop")) { text = "Guess from object", tooltip = "Pick material, size class and flags from the object's name, materials and size." });
            row.Add(new Button(() => Each(RandomName, "Random prop name")) { text = "Random name", tooltip = "Give it a funny name from the built-in list." });
            body.Add(row);
            body.TrackSerializedObjectValue(serializedObject, _ => Info());
            Info();
        }

        void Each(System.Action<PropTag> action, string undoName)
        {
            foreach (var t in targets.OfType<PropTag>())
            {
                Undo.RecordObject(t, undoName);
                action(t);
                EditorUtility.SetDirty(t);
            }
            serializedObject.Update();
            Info();
            Revalidate();
        }

        static void Guess(PropTag t)
        {
            var row = PropBatch.Plan(new[] { t.gameObject })[0];
            t.material = row.material; t.sizeClass = row.sizeClass; t.fixedInPlace = row.fixedInPlace;
            t.windLiftable = row.windLiftable; t.breakable = row.breakable;
        }

        static void RandomName(PropTag t) => t.displayName = PropNameList.Builtin.Pick(t.name, Random.Range(0, int.MaxValue));

        void Info()
        {
            if (_info == null || target == null) return;
            var t = (PropTag)target;
            var data = PropPresets.Material(t.material);
            var s = t.Size;
            string text = $"{t.Weight} · {t.Mass:0.#} kg · {s.x:0.##} × {s.y:0.##} × {s.z:0.##} m";
            if (t.windLiftable && !t.fixedInPlace)
                text += $"\nStarts sliding at {PropWindMath.SlideSpeed(t.Mass, t.WindArea, 1f, data.friction):0.#} m/s of wind, lifts off at {PropWindMath.LiftSpeed(t.Mass, t.WindArea, Mathf.Lerp(0.05f, 0.6f, data.windCatch)):0.#} m/s.";
            _info.text = text;
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var t = (PropTag)target;
            if (t.fixedInPlace && (t.windLiftable))
                yield return AgesIssue.Warning("A prop fixed in place cannot be lifted by the wind.", t).At("windLiftable")
                    .WithFix("Turn wind off", () => AgesUndo.Modify(t, "Fix prop", () => t.windLiftable = false));
            if (t.GetComponentInChildren<Collider>() == null)
                yield return AgesIssue.Warning("The prop has no collider, so it falls through the ground and cannot be hit.", t)
                    .WithFix("Add a box collider", () => AddBoxCollider(t));
            if (t.windLiftable && !t.fixedInPlace && t.GetComponent<PropWindLift>() == null)
                yield return AgesIssue.Warning("Wind-liftable is on but the object has no Prop Wind Lift.", t).At("windLiftable")
                    .WithFix("Apply physics", () => PropBatch.ApplyPhysicsWithUndo(t));
            if (t.breakable && t.GetComponent<PropBreakable>() == null)
                yield return AgesIssue.Warning("Breakable is on but the object has no Prop Breakable.", t).At("breakable")
                    .WithFix("Apply physics", () => PropBatch.ApplyPhysicsWithUndo(t));
            var body = t.GetComponent<Rigidbody>();
            if (!t.fixedInPlace && body != null && !Mathf.Approximately(body.mass, t.Mass))
                yield return AgesIssue.Info($"The Rigidbody mass ({body.mass:0.##} kg) differs from the tag ({t.Mass:0.##} kg).", t)
                    .WithFix("Apply physics", () => PropBatch.ApplyPhysicsWithUndo(t));
        }

        static void AddBoxCollider(PropTag t)
        {
            var c = Undo.AddComponent<BoxCollider>(t.gameObject);
            if (t.TryMeasure(out var size))
            {
                var scale = t.transform.lossyScale;
                c.size = new Vector3(size.x / Mathf.Max(1e-4f, Mathf.Abs(scale.x)), size.y / Mathf.Max(1e-4f, Mathf.Abs(scale.y)), size.z / Mathf.Max(1e-4f, Mathf.Abs(scale.z)));
            }
        }

        void OnSceneGUI()
        {
            var t = target as PropTag;
            if (t == null) return;
            Handles.Label(t.transform.position + Vector3.up * (t.Size.y + 0.2f), $"{t.DisplayName}\n{t.Weight}, {t.Mass:0.#} kg");
        }
    }

    /// <summary>Inspector of wind behaviour: area, drag, lift, threshold and tumble, with the speeds they give.</summary>
    [CustomEditor(typeof(PropWindLift)), CanEditMultipleObjects]
    public sealed class PropWindLiftInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            foreach (var f in new[] { "dragArea", "dragCoefficient", "liftCoefficient", "threshold", "tumble", "maxForce" }) body.Add(Field(f));
            var info = new Label { style = { whiteSpace = WhiteSpace.Normal } };
            info.AddToClassList("ages-muted");
            body.Add(info);
            void Update()
            {
                if (target == null) return;
                var w = (PropWindLift)target;
                var rb = w.GetComponent<Rigidbody>();
                float mass = rb != null ? rb.mass : 1f;
                float friction = w.GetComponent<PropTag>() != null ? PropPresets.Material(w.GetComponent<PropTag>().material).friction : 0.5f;
                info.text = $"With {mass:0.#} kg: slides at {w.SlideSpeed(mass, friction):0.#} m/s, lifts off at {w.LiftSpeed(mass):0.#} m/s. Wind source: {(PropWind.Source != null ? "AGES Wind" : "constant fallback")}.";
            }
            body.TrackSerializedObjectValue(serializedObject, _ => Update());
            Update();
            body.Add(new Button(() =>
            {
                foreach (var w in targets.OfType<PropWindLift>())
                {
                    var tag = w.GetComponent<PropTag>();
                    if (tag == null) continue;
                    AgesUndo.Modify(w, "Fit wind lift", () => w.FitTo(tag));
                }
                serializedObject.Update();
            }) { text = "Fit to prop tag", tooltip = "Take area, lift and threshold from the Prop Tag's material and size." });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var w = (PropWindLift)target;
            var rb = w.GetComponent<Rigidbody>();
            if (rb != null && rb.isKinematic)
                yield return AgesIssue.Warning("The Rigidbody is kinematic, so the wind cannot move it.", w)
                    .WithFix("Make it dynamic", () => AgesUndo.Modify(rb, "Make dynamic", () => rb.isKinematic = false));
            if (w.dragArea <= 0f)
                yield return AgesIssue.Error("The drag area is zero: the wind has nothing to push.", w).At("dragArea")
                    .WithFix("Set area to 0.5 m²", () => AgesUndo.Modify(w, "Set area", () => w.dragArea = 0.5f));
            if (PropWind.Source == null && PropWind.Fallback == Vector3.zero)
                yield return AgesIssue.Info("No wind source yet: install AGES Wind and add a Wind World, or set PropWind.Fallback from code.", w);
        }
    }

    /// <summary>Inspector of breaking: mode, thresholds, debris.</summary>
    [CustomEditor(typeof(PropBreakable)), CanEditMultipleObjects]
    public sealed class PropBreakableInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("mode"));
            var impact = new VisualElement();
            impact.Add(Field("impactThreshold"));
            impact.Add(Field("debrisPrefab"));
            impact.Add(Field("hideOnBreak"));
            var joint = new VisualElement();
            joint.Add(Field("jointBreakForce"));
            joint.Add(Field("jointBreakTorque"));
            var destruct = new VisualElement();
            destruct.Add(Field("destructionCollection"));
            body.Add(impact); body.Add(joint); body.Add(destruct);
            void Show()
            {
                var m = ((PropBreakable)target).mode;
                impact.style.display = m == PropBreakMode.Impact ? DisplayStyle.Flex : DisplayStyle.None;
                joint.style.display = m == PropBreakMode.Joint ? DisplayStyle.Flex : DisplayStyle.None;
                destruct.style.display = m == PropBreakMode.Destruction ? DisplayStyle.Flex : DisplayStyle.None;
            }
            body.TrackSerializedObjectValue(serializedObject, _ => Show());
            Show();
            body.Add(new Button(() =>
            {
                foreach (var b in targets.OfType<PropBreakable>())
                {
                    var tag = b.GetComponent<PropTag>();
                    if (tag != null) AgesUndo.Modify(b, "Fit breakable", () => b.FitTo(tag));
                }
                serializedObject.Update();
            }) { text = "Fit to prop tag", tooltip = "Take thresholds from the Prop Tag's material and mass." });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var b = (PropBreakable)target;
            if (b.mode == PropBreakMode.Joint && b.GetComponent<Joint>() == null)
                yield return AgesIssue.Warning("Joint mode needs a joint on this object (for example a Fixed Joint to the frame it is nailed to).", b).At("mode")
                    .WithFix("Switch to Impact mode", () => AgesUndo.Modify(b, "Break mode", () => b.mode = PropBreakMode.Impact));
            if (b.mode == PropBreakMode.Destruction)
            {
                if (!PropBreakBridge.Available)
                    yield return AgesIssue.Error("Destruction mode needs the AGES Destruction package (com.twest.ages.destruct). Install it from the AGES Hub.", b).At("mode")
                        .WithFix("Switch to Impact mode", () => AgesUndo.Modify(b, "Break mode", () => b.mode = PropBreakMode.Impact));
                else if (b.destructionCollection == null)
                    yield return AgesIssue.Error("Assign a destruction collection asset (Assets > Create > AGES > Destruction).", b).At("destructionCollection");
            }
            if (b.mode == PropBreakMode.Impact && b.GetComponentInChildren<Collider>() == null)
                yield return AgesIssue.Warning("No collider, so nothing can hit it.", b);
        }
    }

    /// <summary>Inspector of a name list: the entries and a sample of picks.</summary>
    [CustomEditor(typeof(PropNameList))]
    public sealed class PropNameListInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var sample = new Label { style = { whiteSpace = WhiteSpace.Normal } };
            sample.AddToClassList("ages-muted");
            body.Add(new Button(() =>
            {
                var list = (PropNameList)target;
                var used = new HashSet<string>();
                sample.text = string.Join("\n", Enumerable.Range(0, 5).Select(i => list.Pick("", Random.Range(0, int.MaxValue), used)));
            }) { text = "Try 5 names", tooltip = "Shows five names picked for objects with no keyword match." });
            body.Add(sample);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var l = (PropNameList)target;
            if (l.entries == null || l.entries.Count == 0)
                yield return AgesIssue.Warning("The list is empty, so props keep their object names.", l)
                    .WithFix("Add the default names", () => AgesUndo.Modify(l, "Add default names", () => l.entries = PropNameList.Defaults()));
            else if (!l.entries.Any(e => string.IsNullOrWhiteSpace(e.keywords)))
                yield return AgesIssue.Info("Every entry has keywords; objects that match none get no name. Add a few entries with no keywords.", l);
        }
    }

    static class PropGizmos
    {
        [DrawGizmo(GizmoType.Selected | GizmoType.Active)]
        static void Draw(PropTag t, GizmoType _)
        {
            Gizmos.color = t.fixedInPlace ? new Color(0.6f, 0.6f, 0.6f, 0.8f) : t.windLiftable ? new Color(0.3f, 0.8f, 1f, 0.8f) : new Color(1f, 0.8f, 0.2f, 0.8f);
            if (t.TryMeasure(out var size) && t.GetComponentInChildren<Renderer>() is Renderer r) Gizmos.DrawWireCube(r.bounds.center, size);
        }
    }
}
