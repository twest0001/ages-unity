// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.IK.Editor
{
    /// <summary>
    /// A procedural humanoid with a real Mecanim Avatar, fingers included: 1.75 m tall, T-pose, facing +Z, left side at +X.
    /// Used by the tests, the validator and the "Test Humanoid" menu entry.
    /// </summary>
    public static class TestHumanoid
    {
        public static GameObject Create(string name = "IK Test Humanoid", bool withAnimator = true)
        {
            var root = new GameObject(name);
            var bones = new Dictionary<HumanBodyBones, Transform>();
            Transform Add(HumanBodyBones id, string n, Transform parent, Vector3 local)
            {
                var t = new GameObject(n).transform;
                t.SetParent(parent, false);
                t.localPosition = local;
                bones[id] = t;
                return t;
            }
            var hips = Add(HumanBodyBones.Hips, "Hips", root.transform, new Vector3(0, 0.95f, 0));
            var spine = Add(HumanBodyBones.Spine, "Spine", hips, new Vector3(0, 0.10f, 0));
            var chest = Add(HumanBodyBones.Chest, "Chest", spine, new Vector3(0, 0.16f, 0));
            var neck = Add(HumanBodyBones.Neck, "Neck", chest, new Vector3(0, 0.30f, 0));
            Add(HumanBodyBones.Head, "Head", neck, new Vector3(0, 0.10f, 0));
            foreach (int side in new[] { 1, -1 })
            {
                string s = side > 0 ? "Left" : "Right";
                var hb = side > 0
                    ? new[] { HumanBodyBones.LeftShoulder, HumanBodyBones.LeftUpperArm, HumanBodyBones.LeftLowerArm, HumanBodyBones.LeftHand,
                              HumanBodyBones.LeftUpperLeg, HumanBodyBones.LeftLowerLeg, HumanBodyBones.LeftFoot, HumanBodyBones.LeftToes }
                    : new[] { HumanBodyBones.RightShoulder, HumanBodyBones.RightUpperArm, HumanBodyBones.RightLowerArm, HumanBodyBones.RightHand,
                              HumanBodyBones.RightUpperLeg, HumanBodyBones.RightLowerLeg, HumanBodyBones.RightFoot, HumanBodyBones.RightToes };
                var shoulder = Add(hb[0], s + "Shoulder", chest, new Vector3(side * 0.06f, 0.24f, 0));
                var upper = Add(hb[1], s + "UpperArm", shoulder, new Vector3(side * 0.12f, 0, 0));
                var lower = Add(hb[2], s + "LowerArm", upper, new Vector3(side * 0.29f, 0, 0));
                var hand = Add(hb[3], s + "Hand", lower, new Vector3(side * 0.27f, 0, 0));
                var thigh = Add(hb[4], s + "UpperLeg", hips, new Vector3(side * 0.09f, -0.05f, 0));
                var calf = Add(hb[5], s + "LowerLeg", thigh, new Vector3(0, -0.42f, 0.01f));
                var foot = Add(hb[6], s + "Foot", calf, new Vector3(0, -0.43f, -0.01f));
                Add(hb[7], s + "Toes", foot, new Vector3(0, -0.04f, 0.13f));
                // Fingers: thumb, index, middle, ring, little; three phalanges each, along the hand's outward axis.
                string[] fn = { "Thumb", "Index", "Middle", "Ring", "Little" };
                string[] pn = { "Proximal", "Intermediate", "Distal" };
                int first = (int)(side > 0 ? HumanBodyBones.LeftThumbProximal : HumanBodyBones.RightThumbProximal);
                for (int f = 0; f < 5; f++)
                {
                    float z = f == 0 ? 0.03f : 0.027f - 0.018f * (f - 1);
                    float y = f == 0 ? -0.015f : 0f;
                    var parent = hand;
                    for (int k = 0; k < 3; k++)
                    {
                        float len = f == 0 ? 0.03f : (k == 0 ? 0.04f : 0.025f);
                        Vector3 at = k == 0
                            ? new Vector3(side * (f == 0 ? 0.02f : 0.085f), y, z)
                            : new Vector3(side * len, 0, 0);
                        if (f == 0 && k == 0) at = new Vector3(side * 0.02f, y, z);
                        parent = Add((HumanBodyBones)(first + f * 3 + k), s + fn[f] + pn[k], parent, at);
                    }
                }
            }
            if (withAnimator)
            {
                var anim = root.AddComponent<Animator>();
                anim.avatar = BuildAvatar(root, bones);
                anim.applyRootMotion = false;
            }
            return root;
        }

        static Avatar BuildAvatar(GameObject root, Dictionary<HumanBodyBones, Transform> bones)
        {
            var human = new List<HumanBone>();
            foreach (var kv in bones)
            {
                string humanName = HumanTrait.BoneName[(int)kv.Key];
                human.Add(new HumanBone { boneName = kv.Value.name, humanName = humanName, limit = new HumanLimit { useDefaultValues = true } });
            }
            var skeleton = new List<SkeletonBone> { new SkeletonBone { name = root.name, position = Vector3.zero, rotation = Quaternion.identity, scale = Vector3.one } };
            foreach (var t in root.GetComponentsInChildren<Transform>())
            {
                if (t == root.transform) continue;
                skeleton.Add(new SkeletonBone { name = t.name, position = t.localPosition, rotation = t.localRotation, scale = t.localScale });
            }
            var description = new HumanDescription
            {
                human = human.ToArray(), skeleton = skeleton.ToArray(),
                upperArmTwist = 0.5f, lowerArmTwist = 0.5f, upperLegTwist = 0.5f, lowerLegTwist = 0.5f,
                armStretch = 0.05f, legStretch = 0.05f, feetSpacing = 0f, hasTranslationDoF = false,
            };
            var avatar = AvatarBuilder.BuildHumanAvatar(root, description);
            avatar.name = root.name + " Avatar";
            return avatar;
        }

        [MenuItem("GameObject/AGES/IK/Test Humanoid", false, 30)]
        static void Menu()
        {
            var go = Create();
            Undo.RegisterCreatedObjectUndo(go, "Create IK test humanoid");
            go.AddComponent<AgesIkCharacter>();
            Selection.activeGameObject = go;
        }
    }
}
