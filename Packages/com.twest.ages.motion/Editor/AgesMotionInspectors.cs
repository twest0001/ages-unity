// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Motion.EditorTools
{
    [CustomEditor(typeof(AgesMotionSchema))]
    [CanEditMultipleObjects]
    public sealed class AgesMotionSchemaEditor : CookedAssetEditor
    {
        protected override void BuildFields(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(AddLocomotion)
            {
                text = "Add Locomotion Channels",
                tooltip = "Trajectory and feet. Bones come from the skeleton's Humanoid avatar or by name.",
            });
        }

        void AddLocomotion()
        {
            var schema = (AgesMotionSchema)target;
            var skeleton = schema.skeleton;
            if (skeleton == null) return;
            var human = new Dictionary<string, string>();
            if (skeleton.avatar != null && skeleton.avatar.isHuman)
                foreach (var bone in skeleton.avatar.humanDescription.human) human[bone.humanName] = bone.boneName;
            string Find(HumanBodyBones part, params string[] words)
            {
                if (human.TryGetValue(HumanTrait.BoneName[(int)part], out var name)) return name;
                return skeleton.boneNames.FirstOrDefault(n => words.All(w => n.IndexOf(w, StringComparison.OrdinalIgnoreCase) >= 0));
            }
            string left = Find(HumanBodyBones.LeftFoot, "left", "foot") ?? Find(HumanBodyBones.LeftFoot, "l_foot");
            string right = Find(HumanBodyBones.RightFoot, "right", "foot") ?? Find(HumanBodyBones.RightFoot, "r_foot");
            AgesUndo.Record(schema, "Add Locomotion Channels");
            schema.AddLocomotionChannels(left, right);
            AgesUndo.Changed(schema);
            serializedObject.Update();
            Revalidate();
        }

        protected override IEnumerable<AgesIssue> Problems(AgesCookedAsset asset)
        {
            var schema = (AgesMotionSchema)asset;
            if (schema.skeleton == null)
            {
                yield return AgesIssue.Warning("Set Skeleton: choose the skeleton the motion data is for.", schema).WithAssignOrCreateAsset<AgesSkeleton>(schema, "skeleton");
                yield break;
            }
            if (schema.channels.Count == 0)
                yield return AgesIssue.Warning("No channels yet.", schema).WithFix("Add locomotion channels", AddLocomotion);
            var named = schema.channels.SelectMany(c => c.bones.Select(b => b.bone).Append(c.bone).Append(c.originBone));
            foreach (string bone in named.Where(b => !string.IsNullOrEmpty(b)).Distinct())
                if (schema.skeleton.FindBone(bone) < 0)
                    yield return AgesIssue.Error($"{schema.skeleton.name} has no bone '{bone}': correct the bone name in the schema, or choose the right skeleton.", schema);
        }
    }

    [CustomEditor(typeof(AgesMotionDatabase))]
    [CanEditMultipleObjects]
    public sealed class AgesMotionDatabaseEditor : CookedAssetEditor
    {
        StatsPanel _stats;

        protected override void BuildFields(VisualElement body)
        {
            AddFields(body);
            var actions = new VisualElement();
            actions.AddToClassList("ages-row");
            actions.Add(new Button(() => AgesMotionDatabaseWindow.Open((AgesMotionDatabase)target)) { text = "Open Database Window" });
            body.Add(actions);
            _stats = new StatsPanel();
            body.Add(_stats);
            ShowStats();
        }

        void ShowStats()
        {
            var d = (AgesMotionDatabase)target;
            if (_stats == null || d == null) return;
            _stats.Set("Poses", d.IsCooked ? d.PoseCount.ToString("N0") : "—");
            _stats.Set("Feature dimensions", d.IsCooked ? d.FeatureDimensions.ToString() : "—");
            _stats.Set("Search index", d.IsCooked ? EditorUtility.FormatBytes(d.IndexBytes) : "—");
        }

        protected override void OnCooked() => ShowStats();

        protected override IEnumerable<AgesIssue> Problems(AgesCookedAsset asset) =>
            AgesMotionDatabaseWindow.Problems((AgesMotionDatabase)asset);
    }
}
