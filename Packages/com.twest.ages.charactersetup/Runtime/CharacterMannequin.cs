// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>
    /// A humanoid built from capsules in a T-pose, with a humanoid Avatar and Mixamo-style bone names. A stand-in for
    /// a character model: handy for trying the ragdoll, wind and outfits before the real model is imported, and for
    /// tests.
    /// </summary>
    public static class CharacterMannequin
    {
        public static GameObject Create(string name = "Mannequin", float height = 1.78f, Color? colour = null, Material material = null)
        {
            var root = new GameObject(name);
            var skin = material;
            if (skin == null) skin = OutfitMaterials.Create(name + " Material", colour ?? new Color(0.78f, 0.62f, 0.5f), Color.black, 0.3f);
            var skeleton = new List<SkeletonBone>();
            var humanBones = new List<HumanBone>();

            Transform Bone(string boneName, string human, Transform parent, Vector3 worldFromRoot)
            {
                var t = new GameObject("mixamorig:" + boneName).transform;
                t.SetParent(parent, false);
                t.position = root.transform.position + worldFromRoot * height;
                if (human != null) humanBones.Add(new HumanBone { boneName = t.name, humanName = human, limit = new HumanLimit { useDefaultValues = true } });
                return t;
            }

            var hips = Bone("Hips", "Hips", root.transform, new Vector3(0, 0.53f, 0));
            var spine = Bone("Spine", "Spine", hips, new Vector3(0, 0.6f, 0));
            var chest = Bone("Spine1", "Chest", spine, new Vector3(0, 0.7f, 0));
            var neck = Bone("Neck", "Neck", chest, new Vector3(0, 0.8f, 0.005f));
            var head = Bone("Head", "Head", neck, new Vector3(0, 0.86f, 0.01f));
            Bone("HeadTop_End", null, head, new Vector3(0, 0.98f, 0.01f));

            foreach (float side in new[] { -1f, 1f })
            {
                string s = side < 0 ? "Left" : "Right";
                var upperArm = Bone(s + "Arm", s + "UpperArm", chest, new Vector3(side * 0.14f, 0.78f, 0));
                var lowerArm = Bone(s + "ForeArm", s + "LowerArm", upperArm, new Vector3(side * 0.31f, 0.78f, 0));
                var hand = Bone(s + "Hand", s + "Hand", lowerArm, new Vector3(side * 0.46f, 0.78f, 0));
                Bone(s + "HandMiddle1", null, hand, new Vector3(side * 0.52f, 0.78f, 0));
                var upperLeg = Bone(s + "UpLeg", s + "UpperLeg", hips, new Vector3(side * 0.055f, 0.5f, 0));
                var lowerLeg = Bone(s + "Leg", s + "LowerLeg", upperLeg, new Vector3(side * 0.06f, 0.27f, 0.005f));
                var foot = Bone(s + "Foot", s + "Foot", lowerLeg, new Vector3(side * 0.06f, 0.045f, 0));
                Bone(s + "ToeBase", null, foot, new Vector3(side * 0.06f, 0.02f, 0.1f));
            }

            // Visuals: a capsule along each bone, a sphere for the head, a box for the torso.
            void Limb(Transform a, Transform b, float radius)
            {
                var v = GameObject.CreatePrimitive(PrimitiveType.Capsule);
                v.name = "Mesh";
                Object.DestroyImmediate(v.GetComponent<Collider>());
                v.transform.SetParent(a, false);
                Vector3 d = b.position - a.position;
                v.transform.position = (a.position + b.position) * 0.5f;
                v.transform.rotation = Quaternion.FromToRotation(Vector3.up, d.normalized);
                v.transform.localScale = Vector3.one;
                v.transform.localScale = new Vector3(radius * 2f, d.magnitude * 0.5f, radius * 2f);
                v.GetComponent<Renderer>().sharedMaterial = skin;
            }
            Limb(hips, spine, 0.085f * height * 0.9f);
            Limb(spine, chest, 0.08f * height);
            Limb(chest, neck, 0.09f * height);
            Limb(neck, head, 0.03f * height);
            var headMesh = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            headMesh.name = "Mesh";
            Object.DestroyImmediate(headMesh.GetComponent<Collider>());
            headMesh.transform.SetParent(head, false);
            headMesh.transform.position = head.position + Vector3.up * (0.06f * height);
            headMesh.transform.localScale = Vector3.one * (0.13f * height);
            headMesh.GetComponent<Renderer>().sharedMaterial = skin;
            foreach (var t in root.GetComponentsInChildren<Transform>())
            {
                if (t.name.Contains("Arm") && !t.name.Contains("Fore")) Limb(t, t.GetChild(0), 0.03f * height);
                else if (t.name.Contains("ForeArm")) Limb(t, t.GetChild(0), 0.025f * height);
                else if (t.name.EndsWith("Hand")) Limb(t, t.GetChild(0), 0.02f * height);
                else if (t.name.EndsWith("UpLeg")) Limb(t, t.GetChild(0), 0.05f * height);
                else if (t.name.EndsWith("Leg") && !t.name.EndsWith("UpLeg")) Limb(t, t.GetChild(0), 0.038f * height);
                else if (t.name.EndsWith("Foot")) Limb(t, t.GetChild(0), 0.03f * height);
            }

            // Humanoid Avatar from the bones in their T-pose.
            skeleton.Add(new SkeletonBone { name = root.name, position = Vector3.zero, rotation = Quaternion.identity, scale = Vector3.one });
            foreach (var t in root.GetComponentsInChildren<Transform>(true))
            {
                if (t == root.transform || !t.name.StartsWith("mixamorig")) continue;
                skeleton.Add(new SkeletonBone { name = t.name, position = t.localPosition, rotation = t.localRotation, scale = t.localScale });
            }
            var animator = root.AddComponent<Animator>();
            var description = new HumanDescription
            {
                human = humanBones.ToArray(), skeleton = skeleton.ToArray(),
                upperArmTwist = 0.5f, lowerArmTwist = 0.5f, upperLegTwist = 0.5f, lowerLegTwist = 0.5f,
                armStretch = 0.05f, legStretch = 0.05f, feetSpacing = 0f, hasTranslationDoF = false,
            };
            var avatar = AvatarBuilder.BuildHumanAvatar(root, description);
            if (avatar != null && avatar.isValid) { avatar.name = name + " Avatar"; animator.avatar = avatar; }
            return root;
        }
    }
}
