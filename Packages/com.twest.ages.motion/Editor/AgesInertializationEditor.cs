// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Motion.EditorTools
{
    [CustomEditor(typeof(AgesInertialization))]
    [CanEditMultipleObjects]
    public sealed class AgesInertializationEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var actions = new VisualElement();
            actions.AddToClassList("ages-row");
            var request = new Button(() =>
            {
                foreach (var t in targets) ((AgesInertialization)t).Request();
            }) { text = "Request Blend", tooltip = "Play mode: blend from the pose on screen with the default duration." };
            actions.Add(request);
            var state = new Label();
            state.AddToClassList("ages-muted");
            actions.Add(state);
            body.Add(actions);
            actions.schedule.Execute(() =>
            {
                var c = target as AgesInertialization;
                request.SetEnabled(Application.isPlaying);
                state.text = c == null || !Application.isPlaying ? "" : c.IsBlending ? "Blending" : $"{c.RequestCount} requests";
            }).Every(100);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesInertialization)target;
            bool character = c.TryGetComponent(out AgesCharacter existing);
            var skeleton = character ? existing.skeleton : c.skeleton;
            if (skeleton == null)
            {
                var issue = AgesIssue.Error(character ? "The character on this object has no skeleton: assign one on the AGES Character." : "Assign a skeleton.", c);
                if (!character) issue.WithAssignOrCreateAsset<AgesSkeleton>(c, "skeleton");
                yield return issue;
            }
            else if (!skeleton.IsCooked)
                yield return AgesIssue.Error($"{skeleton.name} is not cooked.", skeleton)
                    .WithFix("Cook", () => { AgesUndo.Record(skeleton, "Cook Skeleton"); AgesCooker.Cook(skeleton); Revalidate(); });
            else
                foreach (string bone in c.excludedBones)
                    if (skeleton.FindBone(bone) < 0)
                        yield return AgesIssue.Warning($"Excluded bone '{bone}' is not in {skeleton.name}: correct the bone name or remove it from the excluded list.", c);
        }
    }

    [CustomEditor(typeof(AgesInertializeOnEnter))]
    public sealed class AgesInertializeOnEnterEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new HelpBox("Set the transitions into this state to a duration of 0. " +
                                 "The Animator's GameObject needs an AGES Inertialization component.", HelpBoxMessageType.Info));
        }
    }
}
