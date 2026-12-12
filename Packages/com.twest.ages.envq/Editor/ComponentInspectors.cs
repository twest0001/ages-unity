// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Envq.EditorTools
{
    [CustomEditor(typeof(AgesQueryWorld))]
    public sealed class QueryWorldInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var world = (AgesQueryWorld)target;
            int worlds = 0;
            foreach (var w in Object.FindObjectsByType<AgesQueryWorld>())
                if (w.gameObject.scene == world.gameObject.scene) worlds++;
            if (worlds > 1) yield return AgesIssue.Warning("Use one query world per scene: delete the extra Query World objects.", world);
            if (world.maxRounds < 2)
                yield return AgesIssue.Info("With one round a query that traces after projecting takes several frames.", world);
        }
    }

    [CustomEditor(typeof(AgesQueryEntity)), CanEditMultipleObjects]
    public sealed class QueryEntityInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var entity = (AgesQueryEntity)target;
            if (entity.GetComponentInChildren<Collider>() == null)
                yield return AgesIssue.Info("No collider: traces pass through it, and overlap tests do not find it.", entity);
            if (entity.tags.Count > 7) yield return AgesIssue.Error("At most 7 tags.", entity)
                .WithFix("Keep the first 7", () => AgesUndo.Modify(entity, "Trim tags", () => entity.tags.RemoveRange(7, entity.tags.Count - 7)));
        }
    }

    [CustomEditor(typeof(AgesPerception)), CanEditMultipleObjects]
    public sealed class PerceptionInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var listener = (AgesPerception)target;
            if (listener.settings == null) yield return AgesIssue.Warning("Assign Sense Settings: without them it senses nothing.", listener).WithAssignOrCreateAsset<AgesSenseSettings>(listener, "settings");
        }
    }

    [CustomEditor(typeof(AgesNoiseEmitter)), CanEditMultipleObjects]
    public sealed class NoiseEmitterInspector : AgesInspector
    {
        void OnSceneGUI()
        {
            var t = (AgesNoiseEmitter)target;
            if (t.maxRange <= 0f) return;
            Handles.color = new Color(0.3f, 0.9f, 0.5f, 0.9f);
            EditorGUI.BeginChangeCheck();
            float value = Handles.RadiusHandle(Quaternion.identity, t.transform.position, t.maxRange);
            if (EditorGUI.EndChangeCheck())
                AgesUndo.Modify(t, "Change Noise Range", () => t.maxRange = Mathf.Max(0f, value));
        }
    }

    [CustomEditor(typeof(AgesQueryVolumeSet)), CanEditMultipleObjects]
    public sealed class QueryVolumeSetInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var set = (AgesQueryVolumeSet)target;
            if (set.GetComponentInChildren<Collider>() == null)
                yield return AgesIssue.Warning("No collider here or in the children: the set is empty. Add a Collider to this object or a child.", set);
        }
    }

    [CustomEditor(typeof(AgesQueryContext), true), CanEditMultipleObjects]
    public sealed class QueryContextInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var context = (AgesQueryContext)target;
            if (context.GetType() == typeof(AgesQueryContext) && string.IsNullOrEmpty(context.objectTag))
                yield return AgesIssue.Info("No tag: each run request has to supply the values (AddContext).", context);
        }
    }

    [CustomEditor(typeof(AgesHostTest), true), CanEditMultipleObjects]
    public sealed class HostTestInspector : AgesInspector { }

    [CustomEditor(typeof(AgesTeamTable))]
    public sealed class TeamTableInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var table = (AgesTeamTable)target;
            var seen = new HashSet<(int, int)>();
            foreach (var o in table.overrides)
                if (!seen.Add((o.team, o.regards)))
                    yield return AgesIssue.Warning($"{table.NameOf(o.team)} regards {table.NameOf(o.regards)} twice: delete one of the two rows.", table);
        }
    }

    [CustomEditor(typeof(AgesSenseSettings)), CanEditMultipleObjects]
    public sealed class SenseSettingsInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (AgesSenseSettings)target;
            if (s.sight.enabled && s.loseSightRadius < s.sightRadius)
                yield return AgesIssue.Warning("Lose sight radius is below the sight radius; the sight radius is used.", s)
                    .WithFix("Set lose sight radius to the sight radius", () => AgesUndo.Modify(s, "Set lose sight radius", () => s.loseSightRadius = s.sightRadius));
            foreach (var (name, o) in new[] { ("Sight", s.sight), ("Hearing", s.hearing) })
                if (o.enabled && o.affiliation == AgesAffiliation.None)
                    yield return AgesIssue.Warning($"{name} detects no affiliation: it senses nothing. Tick at least one affiliation, or turn {name} off.", s);
        }
    }
}
