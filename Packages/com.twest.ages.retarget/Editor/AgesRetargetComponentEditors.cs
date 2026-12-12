// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Retarget.EditorTools
{
    [CustomEditor(typeof(AgesRetargetRuntime))]
    [CanEditMultipleObjects]
    public sealed class AgesRetargetRuntimeEditor : AgesCharacterEditor
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesRetargetRuntime)target;
            if (c.retargeter == null) yield return AgesIssue.Error("Assign a retargeter.", c).WithAssignOrCreateAsset<AgesRetargeter>(c, "retargeter");
            else if (!c.retargeter.IsCooked)
                yield return AgesIssue.Error($"{c.retargeter.name} is not cooked.", c.retargeter)
                    .WithFix("Cook", () => { AgesUndo.Record(c.retargeter, "Cook Retargeter"); AgesCooker.Cook(c.retargeter); Revalidate(); });
            else
                foreach (var issue in SkeletonIssues(c, c.skeleton != null ? c.skeleton : c.retargeter.targetRig.skeleton))
                    yield return issue;

            if (c.source == null) yield return AgesIssue.Warning("Assign the character to copy the pose from.", c).WithAssignOrCreateInScene<AgesCharacter>(c, "source");
            else if (c.retargeter != null && c.retargeter.sourceRig != null && c.source.skeleton != c.retargeter.sourceRig.skeleton)
                yield return AgesIssue.Error($"{c.source.name} does not use the source rig's skeleton: pick a character that uses the same skeleton, or change the source rig.", c.source);
        }
    }

    [CustomEditor(typeof(AgesIK))]
    [CanEditMultipleObjects]
    public sealed class AgesIKEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(AddAllGoals) { text = "Add The Rig's Goals", tooltip = "One entry for every goal not listed yet." });
        }

        void AddAllGoals()
        {
            var ik = (AgesIK)target;
            if (ik.rig == null) return;
            AgesUndo.Record(ik, "Add Rig Goals");
            foreach (var goal in ik.rig.goals)
                if (ik.goals.TrueForAll(b => b.goal != goal.name)) ik.goals.Add(new AgesIKBinding { goal = goal.name });
            AgesUndo.Changed(ik);
            serializedObject.Update();
            Revalidate();
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var ik = (AgesIK)target;
            if (ik.rig == null)
            {
                yield return AgesIssue.Error("Assign a rig.", ik).WithAssignOrCreateAsset<AgesRig>(ik, "rig");
                yield break;
            }
            if (!ik.rig.IsCooked)
                yield return AgesIssue.Error($"{ik.rig.name} is not cooked.", ik.rig)
                    .WithFix("Cook", () => { AgesUndo.Record(ik.rig, "Cook Rig"); AgesCooker.Cook(ik.rig); Revalidate(); });
            if (ik.rig.solvers.Count == 0) yield return AgesIssue.Warning($"{ik.rig.name} has no solvers, so goals do nothing: open the rig and add a solver.", ik.rig);
            foreach (var binding in ik.goals)
                if (ik.rig.FindGoal(binding.goal) < 0)
                    yield return AgesIssue.Error($"{ik.rig.name} has no goal '{binding.goal}': correct the goal name in Goals, or add that goal to the rig.", ik);
        }
    }
}
