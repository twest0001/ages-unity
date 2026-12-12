// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Motion.EditorTools
{
    [CustomEditor(typeof(AgesMotionWarping))]
    [CanEditMultipleObjects]
    public sealed class AgesMotionWarpingEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new HelpBox("Targets are set from code: SetTarget(\"window name\", transform). " +
                                 "The names are the warp windows authored on the AGES clips.", HelpBoxMessageType.Info));
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesMotionWarping)target;
            bool native = c.TryGetComponent(out AgesCharacter character) && !character.PoseFromTransforms;
            if (!native && !c.TryGetComponent<Animator>(out _))
                yield return AgesIssue.Warning("Needs an AGES Animator, a Motion Matcher or an Animator on this object: add one of them to this GameObject.", c);
            if (!native && c.mecanimClips.Count == 0)
                yield return AgesIssue.Warning("List the AGES clips that match the Animator's states in Mecanim Clips, or nothing is warped.", c);
            foreach (var clip in c.mecanimClips)
                if (clip != null && !clip.IsCooked)
                    yield return AgesIssue.Error($"{clip.name} is not cooked.", clip)
                        .WithFix("Cook", () => { AgesUndo.Record(clip, "Cook Clip"); AgesCooker.Cook(clip); Revalidate(); });
        }
    }

    [CustomEditor(typeof(AgesPoseWarping))]
    [CanEditMultipleObjects]
    public sealed class AgesPoseWarpingEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(() =>
            {
                foreach (var t in targets) GuessBones((AgesPoseWarping)t);
                Revalidate();
            }) { text = "Fill Bones From Humanoid Avatar", tooltip = "Uses the Animator's Humanoid avatar mapping." });
            // Bone and setting changes need a new native warper while playing.
            body.TrackSerializedObjectValue(serializedObject, _ =>
            {
                if (!Application.isPlaying) return;
                foreach (var t in targets) ((AgesPoseWarping)t).Rebuild();
            });
        }

        static void GuessBones(AgesPoseWarping c)
        {
            if (!c.TryGetComponent(out Animator animator) || animator.avatar == null || !animator.isHuman) return;
            string Name(HumanBodyBones bone)
            {
                var t = animator.GetBoneTransform(bone);
                return t != null ? t.name : "";
            }
            AgesUndo.Record(c, "Fill Pose Warping Bones");
            c.pelvisBone = Name(HumanBodyBones.Hips);
            c.spineBones = new List<string>();
            foreach (var bone in new[] { HumanBodyBones.Spine, HumanBodyBones.Chest, HumanBodyBones.UpperChest })
                if (Name(bone).Length > 0) c.spineBones.Add(Name(bone));
            var left = new AgesLegBones { foot = Name(HumanBodyBones.LeftFoot), thigh = Name(HumanBodyBones.LeftUpperLeg) };
            var right = new AgesLegBones { foot = Name(HumanBodyBones.RightFoot), thigh = Name(HumanBodyBones.RightUpperLeg) };
            // A rig without IK foot bones warps the feet themselves.
            left.ikFoot = left.foot;
            right.ikFoot = right.foot;
            c.legs = new List<AgesLegBones> { left, right };
            c.ikFootBones = new List<string> { left.ikFoot, right.ikFoot };
            AgesUndo.Changed(c);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesPoseWarping)target;
            var skeleton = c.TryGetComponent(out AgesCharacter character) ? character.skeleton : null;
            if (skeleton == null)
            {
                yield return AgesIssue.Error("The character on this object has no skeleton: assign one on the AGES Character.", c);
                yield break;
            }
            if (c.spineBones.Count == 0 && c.orientation)
                yield return AgesIssue.Warning("No spine bones: the whole body turns with the legs. Add the spine bone names to Spine Bones, or turn Orientation off.", c);
            if (c.legs.Count == 0 && c.stride)
                yield return AgesIssue.Warning("Stride warping needs at least one leg: add a leg to Legs, or turn Stride off.", c);
            foreach (var leg in c.legs)
                if (skeleton.FindBone(leg.ikFoot) < 0 || skeleton.FindBone(leg.foot) < 0 || skeleton.FindBone(leg.thigh) < 0)
                    yield return AgesIssue.Error($"A leg names a bone that is not in {skeleton.name}: correct the bone names in Legs.", c);
        }
    }
}
