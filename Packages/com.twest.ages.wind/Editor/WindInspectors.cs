// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Wind.Editor
{
    /// <summary>A wind source: directional or point, with gust range.</summary>
    [CustomEditor(typeof(WindSource), true), CanEditMultipleObjects]
    public sealed class WindSourceInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("type"));
            body.Add(Field("strength"));
            body.Add(Field("speed"));
            body.Add(Field("minGust"));
            body.Add(Field("maxGust"));
            var radius = Field("radius");
            body.Add(radius);
            void Refresh() => radius.style.display = ((WindSource)target).type == WindSource.SourceType.Point ? DisplayStyle.Flex : DisplayStyle.None;
            Refresh();
            body.TrackSerializedObjectValue(serializedObject, _ => Refresh());
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (WindSource)target;
            if (s.maxGust < s.minGust)
                yield return AgesIssue.Error("Maximum gust is below minimum gust.", s).At("maxGust")
                    .WithFix("Set max to min", () => AgesUndo.Modify(s, "Fix gust range", () => s.maxGust = s.minGust));
            if (s.type == WindSource.SourceType.Point && s.radius <= 0f) yield return AgesIssue.Warning("A point source with radius zero affects nothing.", s).At("radius")
                    .WithFix("Set radius to 8 m", () => AgesUndo.Modify(s, "Set source radius", () => s.radius = 8f));
        }

        void OnSceneGUI()
        {
            var s = target as WindSource;
            if (!s) return;
            Handles.color = new Color(0.4f, 0.8f, 1f, 0.9f);
            if (s.type == WindSource.SourceType.Point)
            {
                EditorGUI.BeginChangeCheck();
                float r = Handles.RadiusHandle(Quaternion.identity, s.transform.position, s.radius);
                if (EditorGUI.EndChangeCheck())
                {
                    Undo.RecordObject(s, "Edit wind radius");
                    s.radius = Mathf.Max(0f, r);
                    EditorUtility.SetDirty(s);
                }
            }
            else
                Handles.ArrowHandleCap(0, s.transform.position, s.transform.rotation, 2f, EventType.Repaint);
        }
    }

    /// <summary>A grid of wind velocities with a uniform fill; the grid is drawn in the Scene view.</summary>
    [CustomEditor(typeof(WindVelocityVolume)), CanEditMultipleObjects]
    public sealed class WindVelocityVolumeInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var v = (WindVelocityVolume)target;
            var d = v.dimensions;
            if (d.x < 1 || d.y < 1 || d.z < 1 || d.x > 64 || d.y > 64 || d.z > 64)
                yield return AgesIssue.Error("Dimensions must be 1 to 64 cells along each axis.", v).At("dimensions")
                    .WithFix("Clamp", () => AgesUndo.Modify(v, "Clamp wind volume", () => v.dimensions = new Vector3Int(Mathf.Clamp(d.x, 1, 64), Mathf.Clamp(d.y, 1, 64), Mathf.Clamp(d.z, 1, 64))));
        }

        void OnSceneGUI()
        {
            var v = target as WindVelocityVolume;
            if (!v) return;
            Handles.color = new Color(0.4f, 0.8f, 1f, 0.7f);
            using (new Handles.DrawingScope(v.transform.localToWorldMatrix))
                Handles.DrawWireCube(Vector3.zero, Vector3.one);
        }
    }

    /// <summary>Drives a wind source from a built-in wind zone.</summary>
    [CustomEditor(typeof(WindZoneBridge)), CanEditMultipleObjects]
    public sealed class WindZoneBridgeInspector : AgesInspector { }

    /// <summary>A moving capsule that pushes foliage (a character, an animal).</summary>
    [CustomEditor(typeof(WindCapsule)), CanEditMultipleObjects]
    public sealed class WindCapsuleInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (WindCapsule)target;
            if (c.height < c.radius * 2f)
                yield return AgesIssue.Warning("Height is below twice the radius: the capsule becomes a sphere.", c).At("height")
                    .WithFix("Set height", () => AgesUndo.Modify(c, "Fix capsule height", () => c.height = c.radius * 2f));
        }

        void OnSceneGUI()
        {
            var c = target as WindCapsule;
            if (!c) return;
            Handles.color = new Color(0.4f, 0.8f, 1f, 0.9f);
            var t = c.transform;
            float half = Mathf.Max(0f, c.height * 0.5f - c.radius);
            Handles.DrawWireDisc(t.position + Vector3.up * half, Vector3.up, c.radius);
            Handles.DrawWireDisc(t.position - Vector3.up * half, Vector3.up, c.radius);
        }
    }

    /// <summary>Draws one species' instances with the wind foliage shader.</summary>
    [CustomEditor(typeof(WindFoliageRenderer)), CanEditMultipleObjects]
    public sealed class WindFoliageRendererInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var r = (WindFoliageRenderer)target;
            if (!r.species) yield return AgesIssue.Error("No wind species assigned.", r).At("species")
                .WithFix("Create wind species", () => AgesFixes.Assign(r, "species", AgesFixes.CreateAsset<WindSpecies>("Wind")));
            if (!r.material)
            {
                var issue = AgesIssue.Error("No material: use one with the AGES/Wind/Foliage Lit shader.", r).At("material");
                var shader = Shader.Find("AGES/Wind/Foliage Lit");
                if (shader != null)
                    issue.WithFix("Create material", () =>
                    {
                        var m = new Material(shader) { name = "Foliage" };
                        AssetDatabase.CreateAsset(m, AgesPaths.Unique(AgesPaths.Shared("Wind"), "Foliage", "mat"));
                        AgesFixes.Assign(r, "material", m);
                    });
                yield return issue;
            }
        }
    }

    /// <summary>The foliage types of an ecosystem and the rules that seed and age them.</summary>
    [CustomEditor(typeof(FoliageEcosystem)), CanEditMultipleObjects]
    public sealed class FoliageEcosystemInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var e = (FoliageEcosystem)target;
            if (e.types == null) yield break;
            for (int i = 0; i < e.types.Length; i++)
                if (e.types[i] != null && !e.types[i].species)
                    yield return AgesIssue.Error($"Foliage type {i} has no wind species: assign a Wind Species to that type.", e).At("types");
        }
    }

    /// <summary>Scatters an ecosystem over the ground below; Generate and Clear are undoable.</summary>
    [CustomEditor(typeof(FoliagePatch))]
    public sealed class FoliagePatchInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(new Button(() =>
            {
                var patch = (FoliagePatch)target;
                Undo.RegisterFullObjectHierarchyUndo(patch.gameObject, "Generate foliage");
                int placed = patch.Generate();
                Debug.Log($"[ages:wind] {patch.name}: {placed} plants");
                EditorUtility.SetDirty(patch);
            }) { text = "Generate" });
            row.Add(new Button(() =>
            {
                var patch = (FoliagePatch)target;
                Undo.RegisterFullObjectHierarchyUndo(patch.gameObject, "Clear foliage");
                patch.Clear();
                EditorUtility.SetDirty(patch);
            }) { text = "Clear" });
            body.Add(row);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var p = (FoliagePatch)target;
            if (!p.ecosystem) yield return AgesIssue.Error("No ecosystem assigned: Generate has nothing to plant.", p).At("ecosystem")
                .WithFix("Create ecosystem", () => AgesFixes.Assign(p, "ecosystem", AgesFixes.CreateAsset<FoliageEcosystem>("Wind")));
        }
    }

    /// <summary>Wind force: a blast, pulse or continuous push; Fire plays the event.</summary>
    [CustomEditor(typeof(WindForce)), CanEditMultipleObjects]
    public sealed class WindForceInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var fire = new Button(() => { foreach (var t in targets) ((WindForce)t).Fire(); }) { text = "Fire event" };
            body.Add(fire);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var f = (WindForce)target;
            if (f.radius <= 0f) yield return AgesIssue.Warning("Radius is zero: the force reaches nothing.", f).At("radius")
                .WithFix("Set radius to 8 m", () => AgesUndo.Modify(f, "Set force radius", () => f.radius = 8f));
        }
    }
}

namespace Ages.Wind.Editor
{
    /// <summary>The wind world that gathers sources and drives foliage; one per scene.</summary>
    [CustomEditor(typeof(WindWorld), true), CanEditMultipleObjects]
    public sealed class WindWorldInspector : AgesInspector { }
}
