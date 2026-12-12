// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Anim;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Anim.EditorTools
{
    /// <summary>Inspector of AGES character components: fields, skeleton checks and, in Play mode, the pose slice.</summary>
    [CustomEditor(typeof(AgesCharacter), true)]
    [CanEditMultipleObjects]
    public class AgesCharacterEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var live = new Label();
            live.AddToClassList("ages-muted");
            body.Add(live);
            live.schedule.Execute(() =>
            {
                var c = target as AgesCharacter;
                live.text = Application.isPlaying && c != null && c.IsRegistered
                    ? $"In the animation world: {c.skeleton.BoneCount} bones at pose offset {c.PoseOffset}." : "";
                live.style.display = live.text.Length > 0 ? DisplayStyle.Flex : DisplayStyle.None;
            }).Every(250);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => SkeletonIssues((AgesCharacter)target, ((AgesCharacter)target).skeleton);

        public IEnumerable<AgesIssue> SkeletonIssues(AgesCharacter character, AgesSkeleton skeleton)
        {
            if (skeleton == null)
            {
                yield return AgesIssue.Error("Assign a skeleton.", character).WithAssignOrCreateAsset<AgesSkeleton>(character, "skeleton");
                yield break;
            }
            if (!skeleton.IsCooked)
            {
                yield return AgesIssue.Error($"{skeleton.name} is not cooked.", skeleton)
                    .WithFix("Cook", () => { AgesUndo.Record(skeleton, "Cook Skeleton"); AgesCooker.Cook(skeleton); Revalidate(); });
                yield break;
            }
            var bones = skeleton.Bind(character.Root);
            int missing = 0;
            string first = null;
            for (int i = 0; i < bones.Length; i++)
                if (bones[i] == null)
                {
                    missing++;
                    first ??= skeleton.boneNames[i];
                }
            if (missing > 0)
                yield return AgesIssue.Warning($"{missing} bone(s) of {skeleton.name} are not under {character.Root.name}, e.g. '{first}'.", character);
        }
    }

    [CustomEditor(typeof(AgesAnimationWorld))]
    public sealed class AgesAnimationWorldEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var stats = new Label();
            body.Add(stats);
            stats.schedule.Execute(() =>
            {
                var world = target as AgesAnimationWorld;
                stats.text = world == null || !Application.isPlaying
                    ? "One per scene; created on demand. Characters join it when they are enabled."
                    : $"{world.Characters.Count} characters, last frame {world.LastFrameMilliseconds:F2} ms on the main thread.";
            }).Every(250);
        }
    }
}
