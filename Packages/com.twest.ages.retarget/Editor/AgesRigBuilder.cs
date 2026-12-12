// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.Retarget.EditorTools
{
    /// <summary>Fills a rig from a Humanoid avatar's bone mapping: standard chains, hand and foot goals, a full-body solver.</summary>
    public static class AgesRigBuilder
    {
        /// <summary>Replaces the rig's chains, goals and solvers. Throws when the skeleton has no Humanoid avatar.</summary>
        public static void FromHumanoid(AgesRig rig)
        {
            var skeleton = rig.skeleton;
            if (skeleton == null) throw new InvalidOperationException("set Skeleton first");
            var avatar = skeleton.avatar;
            if (avatar == null || !avatar.isHuman)
                throw new InvalidOperationException($"{skeleton.name} has no Humanoid avatar; set one on the skeleton, or author the chains by hand");

            var bones = new Dictionary<string, string>(); // Mecanim human name -> bone name
            foreach (var h in avatar.humanDescription.human)
                if (skeleton.FindBone(h.boneName) >= 0) bones[h.humanName] = h.boneName;
            string Bone(HumanBodyBones b) => bones.TryGetValue(HumanTrait.BoneName[(int)b], out var name) ? name : null;

            rig.chains.Clear();
            rig.goals.Clear();
            rig.solvers.Clear();
            rig.retargetRoot = Bone(HumanBodyBones.Hips);

            void Goal(string name, HumanBodyBones at)
            {
                if (Bone(at) != null) rig.goals.Add(new AgesRigGoal { name = name, bone = Bone(at) });
            }

            // A chain runs from the first of `from` that exists to the last of `to` that does.
            void Chain(string name, HumanBodyBones[] from, HumanBodyBones[] to, string goal = null)
            {
                string start = null, end = null;
                foreach (var b in from)
                    if ((start = Bone(b)) != null) break;
                foreach (var b in to)
                    if ((end = Bone(b)) != null) break;
                if (start == null) return;
                rig.chains.Add(new AgesRigChain
                {
                    name = name, startBone = start, endBone = end ?? start,
                    goal = goal != null && rig.FindGoal(goal) >= 0 ? goal : null,
                });
            }

            Goal("LeftHand", HumanBodyBones.LeftHand);
            Goal("RightHand", HumanBodyBones.RightHand);
            Goal("LeftFoot", HumanBodyBones.LeftFoot);
            Goal("RightFoot", HumanBodyBones.RightFoot);

            Chain("Spine", new[] { HumanBodyBones.Spine },
                new[] { HumanBodyBones.UpperChest, HumanBodyBones.Chest, HumanBodyBones.Spine });
            Chain("Neck", new[] { HumanBodyBones.Neck }, new[] { HumanBodyBones.Neck });
            Chain("Head", new[] { HumanBodyBones.Head }, new[] { HumanBodyBones.Head });
            foreach (string side in new[] { "Left", "Right" })
            {
                HumanBodyBones B(string part) => (HumanBodyBones)Enum.Parse(typeof(HumanBodyBones), side + part);
                Chain(side + "Clavicle", new[] { B("Shoulder") }, new[] { B("Shoulder") });
                Chain(side + "Arm", new[] { B("UpperArm") }, new[] { B("Hand") }, side + "Hand");
                Chain(side + "Leg", new[] { B("UpperLeg") }, new[] { B("Foot") }, side + "Foot");
                Chain(side + "Toe", new[] { B("Toes") }, new[] { B("Toes") });
                foreach (string finger in new[] { "Thumb", "Index", "Middle", "Ring", "Little" })
                    Chain(side + finger, new[] { B(finger + "Proximal") },
                        new[] { B(finger + "Distal"), B(finger + "Intermediate"), B(finger + "Proximal") });
            }

            if (rig.retargetRoot != null && rig.goals.Count > 0)
            {
                var solver = new FullBodySolver { rootBone = rig.retargetRoot };
                foreach (var g in rig.goals) solver.goals.Add(new AgesFbikGoal { goal = g.name });
                rig.solvers.Add(solver);
            }
        }
    }
}
