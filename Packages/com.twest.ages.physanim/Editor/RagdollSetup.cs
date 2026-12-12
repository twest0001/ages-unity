// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEditor;
using UnityEngine;

namespace Ages.PhysAnim.EditorTools
{
    /// <summary>
    /// Builds a ragdoll for a humanoid Animator: a capsule from each major bone to
    /// the next, limit joints with human-like ranges and a parent-space control per
    /// joint. The result is a starting point; edit it in the inspector.
    /// </summary>
    public static class RagdollSetup
    {
        struct Part
        {
            public HumanBodyBones bone, end, parent;
            public float mass, radius, twist, swing1, swing2, strength;
        }

        static Part P(HumanBodyBones bone, HumanBodyBones end, HumanBodyBones parent, float mass, float radius,
                      float twist = 0, float swing1 = 0, float swing2 = 0, float strength = 12f) =>
            new Part { bone = bone, end = end, parent = parent, mass = mass, radius = radius, twist = twist,
                       swing1 = swing1, swing2 = swing2, strength = strength };

        // Radius is a fraction of the character's height; LastBone: no parent or no end.
        static readonly Part[] s_Parts =
        {
            P(HumanBodyBones.Hips, HumanBodyBones.Spine, HumanBodyBones.LastBone, 12, 0.07f),
            P(HumanBodyBones.Spine, HumanBodyBones.Chest, HumanBodyBones.Hips, 10, 0.065f, 15, 25, 25, 16),
            P(HumanBodyBones.Chest, HumanBodyBones.Head, HumanBodyBones.Spine, 18, 0.075f, 15, 25, 25, 16),
            P(HumanBodyBones.Head, HumanBodyBones.LastBone, HumanBodyBones.Chest, 5, 0.06f, 40, 40, 40, 10),
            P(HumanBodyBones.LeftUpperArm, HumanBodyBones.LeftLowerArm, HumanBodyBones.Chest, 2.5f, 0.028f, 60, 90, 90, 10),
            P(HumanBodyBones.LeftLowerArm, HumanBodyBones.LeftHand, HumanBodyBones.LeftUpperArm, 1.5f, 0.024f, 45, 75, 5, 8),
            P(HumanBodyBones.RightUpperArm, HumanBodyBones.RightLowerArm, HumanBodyBones.Chest, 2.5f, 0.028f, 60, 90, 90, 10),
            P(HumanBodyBones.RightLowerArm, HumanBodyBones.RightHand, HumanBodyBones.RightUpperArm, 1.5f, 0.024f, 45, 75, 5, 8),
            P(HumanBodyBones.LeftUpperLeg, HumanBodyBones.LeftLowerLeg, HumanBodyBones.Hips, 8, 0.045f, 20, 70, 40, 16),
            P(HumanBodyBones.LeftLowerLeg, HumanBodyBones.LeftFoot, HumanBodyBones.LeftUpperLeg, 4, 0.034f, 10, 70, 5, 14),
            P(HumanBodyBones.RightUpperLeg, HumanBodyBones.RightLowerLeg, HumanBodyBones.Hips, 8, 0.045f, 20, 70, 40, 16),
            P(HumanBodyBones.RightLowerLeg, HumanBodyBones.RightFoot, HumanBodyBones.RightUpperLeg, 4, 0.034f, 10, 70, 5, 14),
        };

        static HumanBodyBones ParentOf(HumanBodyBones bone)
        {
            foreach (var part in s_Parts)
                if (part.bone == bone)
                    return part.parent;
            return HumanBodyBones.LastBone;
        }

        [MenuItem("GameObject/AGES/Physics Animation/Set Up Ragdoll", false, 20)]
        static void SetUp()
        {
            var go = Selection.activeGameObject;
            var animator = go != null ? go.GetComponent<Animator>() : null;
            if (animator == null || !animator.isHuman)
            {
                Debug.LogWarning("[ages:physanim] Select a character with a humanoid Animator.", go);
                return;
            }
            var skeletonPath = EditorUtility.OpenFilePanel("The character's AGES Skeleton", Application.dataPath, "asset");
            if (string.IsNullOrEmpty(skeletonPath)) return;
            var skeleton = AssetDatabase.LoadAssetAtPath<AgesSkeleton>(FileUtil.GetProjectRelativePath(skeletonPath));
            if (skeleton == null)
            {
                Debug.LogWarning("[ages:physanim] That file is not an AGES Skeleton.", go);
                return;
            }
            var asset = ScriptableObject.CreateInstance<AgesRagdollAsset>();
            asset.skeleton = skeleton;
            Build(asset, animator);
            var path = Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Physical Animation"), $"{go.name} Ragdoll");
            AssetDatabase.CreateAsset(asset, path);
            RagdollIssues.Cook(asset);
            AssetDatabase.SaveAssets();
            var ragdoll = go.GetComponent<AgesRagdoll>();
            if (ragdoll == null) ragdoll = Undo.AddComponent<AgesRagdoll>(go);
            Undo.RecordObject(ragdoll, "Set up ragdoll");
            ragdoll.asset = asset;
            EditorGUIUtility.PingObject(asset);
        }

        /// <summary>Fills bodies, joints and controls from a humanoid Animator.</summary>
        public static void Build(AgesRagdollAsset asset, Animator animator) =>
            Build(asset, animator.transform, animator.GetBoneTransform);

        /// <summary>The same from any rig: `find` names the bone for each role, or returns null.</summary>
        public static void Build(AgesRagdollAsset asset, Transform root, Func<HumanBodyBones, Transform> find)
        {
            asset.bodies.Clear();
            asset.joints.Clear();
            asset.controls.Clear();
            asset.disabledPairs.Clear();
            var head = find(HumanBodyBones.Head);
            float height = head != null ? Mathf.Max(0.3f, (head.position.y - root.position.y) * 1.12f) : 1.8f;
            float scale = Mathf.Abs(root.lossyScale.x);
            var made = new Dictionary<HumanBodyBones, string>();
            foreach (var part in s_Parts)
            {
                var bone = find(part.bone);
                if (bone == null || asset.skeleton.FindBone(bone.name) < 0) continue;
                var end = part.end == HumanBodyBones.LastBone ? null : find(part.end);
                // Model units at scale 1, not bone-local ones: an armature may carry its own scale.
                var toEnd = end != null
                    ? Quaternion.Inverse(bone.rotation) * (end.position - bone.position) / Mathf.Max(scale, 1e-4f)
                    : bone.InverseTransformDirection(Vector3.up) * (height * 0.1f / Mathf.Max(scale, 1e-4f));
                float radius = part.radius * height / Mathf.Max(scale, 1e-4f);
                var shape = new RagdollShape
                {
                    kind = RagdollShapeKind.Capsule,
                    center = toEnd * 0.5f,
                    rotation = Quaternion.FromToRotation(Vector3.up, toEnd.normalized).eulerAngles,
                    radius = radius,
                    halfHeight = Mathf.Max(0f, toEnd.magnitude * 0.5f - radius),
                };
                // The library scales mass with the character; store it at scale 1.
                // The hips follow the animation and carry the rest; Drop frees them.
                var body = new RagdollBody
                {
                    bone = bone.name,
                    mass = part.mass / Mathf.Max(scale * scale * scale, 1e-6f),
                    kinematic = part.parent == HumanBodyBones.LastBone,
                };
                body.shapes.Add(shape);
                asset.bodies.Add(body);
                made[part.bone] = bone.name;

                // A character may lack a chest or spine: joint to the nearest body above.
                var above = part.parent;
                string parent = null;
                while (above != HumanBodyBones.LastBone && !made.TryGetValue(above, out parent)) above = ParentOf(above);
                if (parent == null) continue;
                var twist = toEnd.normalized;
                var across = bone.InverseTransformDirection(root.right);
                if (Vector3.Cross(twist, across).sqrMagnitude < 1e-3f)
                    across = bone.InverseTransformDirection(root.forward);
                asset.joints.Add(new RagdollJoint
                {
                    bone = bone.name, parentBone = parent, twistAxis = twist, swingAxis = across,
                    twist = part.twist, swing1 = part.swing1, swing2 = part.swing2,
                });
                asset.controls.Add(new RagdollControl
                {
                    name = bone.name, bone = bone.name, parentBone = parent, angularStrength = part.strength,
                });
                // Neighbouring capsules overlap at the joint; siblings under one parent may too.
                asset.disabledPairs.Add(new RagdollBonePair { a = parent, b = bone.name });
            }
        }
    }
}
