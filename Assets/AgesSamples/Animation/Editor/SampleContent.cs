// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What the validator and the sample builder both author for the procedural rigs.
using System;
using Ages.Anim;
using Ages.Motion;
using Ages.Retarget;
using UnityEditor;
using UnityEngine;

namespace Ages.Samples.Animation
{
    public static class SampleContent
    {
        /// <summary>Retarget root, four full-body goals and the chains of a procedural rig.</summary>
        /// <summary>A 90 degree preferred bend turning the bone toward a model direction.</summary>
        static AgesFbikBone Bend(ProceduralRig rig, string bone, string child, Vector3 toward)
        {
            Vector3 from = rig[child].localPosition.normalized;
            Vector3 to = Quaternion.Inverse(rig[bone].rotation) * toward;
            Vector3 angles = Vector3.Cross(from, to).normalized * 90f;
            // The solver's Euler order: positive x and y are left-handed, z right-handed.
            return new AgesFbikBone
            {
                bone = bone, usePreferredAngles = true,
                preferredAngles = new Vector3(-angles.x, -angles.y, angles.z),
            };
        }

        public static void FillRig(AgesRig asset, ProceduralRig rig, AgesSkeleton skeleton)
        {
            var roles = rig.roles;
            asset.skeleton = skeleton;
            asset.retargetRoot = roles.hips;
            var solver = new FullBodySolver { rootBone = roles.hips };
            foreach (var (name, bone) in new[]
                     {
                         ("LeftHand", roles.left.hand), ("RightHand", roles.right.hand),
                         ("LeftFoot", roles.left.foot), ("RightFoot", roles.right.foot),
                     })
            {
                asset.goals.Add(new AgesRigGoal { name = name, bone = bone });
                solver.goals.Add(new AgesFbikGoal { goal = name });
            }
            // Knees bend back and elbows forward; without this a straight limb has no side to bend to.
            foreach (var side in new[] { roles.left, roles.right })
            {
                solver.bones.Add(Bend(rig, side.lowerLeg, side.foot, Vector3.back));
                solver.bones.Add(Bend(rig, side.lowerArm, side.hand, Vector3.forward));
            }
            asset.solvers.Add(solver);
            void Chain(string name, string start, string end, string goal = null) =>
                asset.chains.Add(new AgesRigChain { name = name, startBone = start, endBone = end, goal = goal });
            Chain("Spine", roles.spine[0], roles.spine[roles.spine.Length - 1]);
            Chain("Neck", roles.neck[0], roles.neck[roles.neck.Length - 1]);
            Chain("Head", roles.head, roles.head);
            foreach (var (side, name) in new[] { (roles.left, "Left"), (roles.right, "Right") })
            {
                Chain(name + "Clavicle", side.clavicle, side.clavicle);
                Chain(name + "Arm", side.upperArm, side.hand, name + "Hand");
                Chain(name + "Leg", side.upperLeg, side.foot, name + "Foot");
                Chain(name + "Toe", side.toes, side.toes);
            }
        }

        /// <summary>Rig B rests in an A-pose: turn its arms up 45 degrees to meet Rig A's T-pose.</summary>
        public static AgesRetargetPose TPose(ProceduralRig b)
        {
            var pose = new AgesRetargetPose { name = "T-pose" };
            pose.rotations.Add(new AgesBoneRotation { bone = b.roles.left.upperArm, offset = Quaternion.Euler(0, 0, -45f) });
            pose.rotations.Add(new AgesBoneRotation { bone = b.roles.right.upperArm, offset = Quaternion.Euler(0, 0, 45f) });
            return pose;
        }

        /// <summary>A one second hop: 2 m forward over an arc with the legs tucked.</summary>
        public static AnimationClip Vault(ProceduralRig rig)
        {
            var clip = GaitGenerator.Generate(rig, new GaitSpec { name = "Vault", duration = 1f });
            var root = new[] { new AnimationCurve(), new AnimationCurve(), new AnimationCurve() };
            const int frames = 30;
            for (int f = 0; f <= frames; f++)
            {
                float u = f / (float)frames;
                root[0].AddKey(u, 0f);
                root[1].AddKey(u, 0.6f * Mathf.Sin(u * Mathf.PI));
                root[2].AddKey(u, 2f * u);
            }
            for (int i = 0; i < 3; i++)
                clip.SetCurve(rig.Path(rig.roles.root), typeof(Transform), "localPosition." + "xyz"[i], root[i]);

            void Bend(string bone, float degrees)
            {
                var rest = rig[bone].localRotation;
                var curves = new[] { new AnimationCurve(), new AnimationCurve(), new AnimationCurve(), new AnimationCurve() };
                for (int f = 0; f <= frames; f++)
                {
                    float u = f / (float)frames;
                    var q = rest * Quaternion.Euler(degrees * Mathf.Sin(u * Mathf.PI), 0, 0);
                    for (int i = 0; i < 4; i++) curves[i].AddKey(u, q[i]);
                }
                for (int i = 0; i < 4; i++)
                    clip.SetCurve(rig.Path(bone), typeof(Transform), "localRotation." + "xyzw"[i], curves[i]);
            }
            foreach (var side in new[] { rig.roles.left, rig.roles.right })
            {
                Bend(side.upperLeg, -75f);
                Bend(side.lowerLeg, 95f);
            }
            return clip;
        }

        public static AgesClipWindow VaultWindow() => new AgesClipWindow
        {
            kind = AgesWindowKind.Warp,
            name = "Vault",
            start = 0.2f,
            end = 1f,
            warpMode = AgesWarpMode.Skew,
            warpFlags = AgesWarpFlags.Translation | AgesWarpFlags.Rotation,
            rotationTimeMultiplier = 1f,
        };
    }
}
