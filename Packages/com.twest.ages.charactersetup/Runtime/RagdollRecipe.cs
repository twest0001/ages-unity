// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>How loose a ragdoll's joints are.</summary>
    public enum RagdollStyle
    {
        [Tooltip("Human limits.")] Realistic,
        [Tooltip("Looser limits: limbs flop further, for comic falls.")] Floppy,
        [Tooltip("Tighter limits: heavier, stiffer falls.")] Stiff,
    }

    /// <summary>The body parts of the ragdoll with their mass share, size and joint limits.</summary>
    public static class RagdollRecipe
    {
        public enum Shape { Capsule, Sphere, Box }

        public enum JointKind
        {
            /// <summary>Twist along the bone, two swings.</summary>
            Ball,
            /// <summary>Elbow and knee: bends one way about a hinge axis.</summary>
            Hinge,
        }

        public struct Part
        {
            public HumanBodyBones bone, parent, end;
            /// <summary>Share of the total mass; the shares are normalized to the bones present.</summary>
            public float mass;
            /// <summary>Capsule or sphere radius as a fraction of the character's height.</summary>
            public float radius;
            public Shape shape;
            public JointKind joint;
            /// <summary>Twist range in degrees (Ball), or hinge range (Hinge: low is the straight side).</summary>
            public float twistLow, twistHigh;
            /// <summary>Swing limits in degrees about the secondary axis and about the third axis.</summary>
            public float swing1, swing2;
        }

        static Part P(HumanBodyBones bone, HumanBodyBones parent, HumanBodyBones end, float mass, float radius, Shape shape,
                      JointKind joint, float twistLow, float twistHigh, float swing1, float swing2) =>
            new Part { bone = bone, parent = parent, end = end, mass = mass, radius = radius, shape = shape, joint = joint,
                       twistLow = twistLow, twistHigh = twistHigh, swing1 = swing1, swing2 = swing2 };

        const HumanBodyBones None = HumanBodyBones.LastBone;

        /// <summary>Parents come first. A part whose parent bone is missing joins the nearest part above it.</summary>
        public static readonly Part[] Parts =
        {
            P(HumanBodyBones.Hips, None, HumanBodyBones.Spine, 0.14f, 0.07f, Shape.Capsule, JointKind.Ball, 0, 0, 0, 0),
            P(HumanBodyBones.Spine, HumanBodyBones.Hips, HumanBodyBones.Chest, 0.10f, 0.065f, Shape.Capsule, JointKind.Ball, -15, 15, 20, 20),
            P(HumanBodyBones.Chest, HumanBodyBones.Spine, HumanBodyBones.Neck, 0.20f, 0.075f, Shape.Capsule, JointKind.Ball, -15, 15, 20, 15),
            P(HumanBodyBones.Neck, HumanBodyBones.Chest, HumanBodyBones.Head, 0.02f, 0.035f, Shape.Capsule, JointKind.Ball, -30, 30, 30, 30),
            P(HumanBodyBones.Head, HumanBodyBones.Neck, None, 0.07f, 0.06f, Shape.Sphere, JointKind.Ball, -40, 40, 35, 35),
            P(HumanBodyBones.LeftUpperArm, HumanBodyBones.Chest, HumanBodyBones.LeftLowerArm, 0.03f, 0.03f, Shape.Capsule, JointKind.Ball, -60, 60, 80, 90),
            P(HumanBodyBones.LeftLowerArm, HumanBodyBones.LeftUpperArm, HumanBodyBones.LeftHand, 0.017f, 0.025f, Shape.Capsule, JointKind.Hinge, -3, 145, 40, 5),
            P(HumanBodyBones.LeftHand, HumanBodyBones.LeftLowerArm, None, 0.006f, 0.025f, Shape.Capsule, JointKind.Ball, -20, 20, 50, 50),
            P(HumanBodyBones.RightUpperArm, HumanBodyBones.Chest, HumanBodyBones.RightLowerArm, 0.03f, 0.03f, Shape.Capsule, JointKind.Ball, -60, 60, 80, 90),
            P(HumanBodyBones.RightLowerArm, HumanBodyBones.RightUpperArm, HumanBodyBones.RightHand, 0.017f, 0.025f, Shape.Capsule, JointKind.Hinge, -3, 145, 40, 5),
            P(HumanBodyBones.RightHand, HumanBodyBones.RightLowerArm, None, 0.006f, 0.025f, Shape.Capsule, JointKind.Ball, -20, 20, 50, 50),
            P(HumanBodyBones.LeftUpperLeg, HumanBodyBones.Hips, HumanBodyBones.LeftLowerLeg, 0.10f, 0.05f, Shape.Capsule, JointKind.Ball, -30, 30, 80, 45),
            P(HumanBodyBones.LeftLowerLeg, HumanBodyBones.LeftUpperLeg, HumanBodyBones.LeftFoot, 0.0465f, 0.038f, Shape.Capsule, JointKind.Hinge, -3, 140, 8, 3),
            P(HumanBodyBones.LeftFoot, HumanBodyBones.LeftLowerLeg, None, 0.0145f, 0.03f, Shape.Box, JointKind.Ball, -15, 15, 35, 20),
            P(HumanBodyBones.RightUpperLeg, HumanBodyBones.Hips, HumanBodyBones.RightLowerLeg, 0.10f, 0.05f, Shape.Capsule, JointKind.Ball, -30, 30, 80, 45),
            P(HumanBodyBones.RightLowerLeg, HumanBodyBones.RightUpperLeg, HumanBodyBones.RightFoot, 0.0465f, 0.038f, Shape.Capsule, JointKind.Hinge, -3, 140, 8, 3),
            P(HumanBodyBones.RightFoot, HumanBodyBones.RightLowerLeg, None, 0.0145f, 0.03f, Shape.Box, JointKind.Ball, -15, 15, 35, 20),
        };

        /// <summary>Scale on every joint limit for a style.</summary>
        public static float LimitScale(RagdollStyle style) => style switch
        {
            RagdollStyle.Floppy => 1.5f,
            RagdollStyle.Stiff => 0.6f,
            _ => 1f,
        };

        /// <summary>Extra joint damping (joint drive damper) for a style; heavier falls settle sooner.</summary>
        public static float Damping(RagdollStyle style) => style switch
        {
            RagdollStyle.Floppy => 0.02f,
            RagdollStyle.Stiff => 0.2f,
            _ => 0.08f,
        };

        public static bool IsLeft(HumanBodyBones b) =>
            b == HumanBodyBones.LeftUpperArm || b == HumanBodyBones.LeftLowerArm || b == HumanBodyBones.LeftHand ||
            b == HumanBodyBones.LeftUpperLeg || b == HumanBodyBones.LeftLowerLeg || b == HumanBodyBones.LeftFoot;
    }
}
