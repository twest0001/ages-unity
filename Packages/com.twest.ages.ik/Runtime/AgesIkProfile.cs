// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.IK
{
    /// <summary>A bone by its Mecanim role or, when the rig is not humanoid, by its path under the character root.</summary>
    [Serializable]
    public struct IkBone
    {
        [Tooltip("The Mecanim bone, used when the Animator has a humanoid Avatar. Last Bone = use the path.")]
        public HumanBodyBones human;
        [Tooltip("Path of the bone under the character root, for rigs without a humanoid Avatar.")]
        public string path;

        public static IkBone Of(HumanBodyBones bone) => new IkBone { human = bone, path = "" };
        public static IkBone None => new IkBone { human = HumanBodyBones.LastBone, path = "" };
        public bool IsSet => human != HumanBodyBones.LastBone || !string.IsNullOrEmpty(path);

        public Transform Resolve(Transform root, Animator animator)
        {
            if (human != HumanBodyBones.LastBone && animator != null && animator.isHuman)
                return animator.GetBoneTransform(human);
            if (string.IsNullOrEmpty(path) || root == null) return null;
            return root.Find(path) ?? FindByName(root, path);
        }

        static Transform FindByName(Transform t, string name)
        {
            if (t.name == name) return t;
            for (int i = 0; i < t.childCount; i++)
            {
                var found = FindByName(t.GetChild(i), name);
                if (found != null) return found;
            }
            return null;
        }

        public override string ToString() => human != HumanBodyBones.LastBone ? human.ToString() : (string.IsNullOrEmpty(path) ? "(none)" : path);
    }

    /// <summary>Three bones that bend at the middle one: an arm or a leg. Names follow the retargeting rig templates.</summary>
    [Serializable]
    public sealed class IkChain
    {
        public string name = "Chain";
        public IkBone root, mid, end;
        [Tooltip("A leg bends forward at the knee, an arm backward at the elbow.")] public bool leg;
        [Tooltip("Direction the middle joint bends toward, in character space. Zero = forward for legs, backward for arms.")]
        public Vector3 bendHint;
    }

    [Serializable]
    public sealed class IkHand
    {
        public string name = "Hand";
        [Tooltip("Name of the arm chain that carries the hand.")] public string arm = "";
        [Tooltip("Thumb, index, middle, ring, little; three bones each, proximal first. Missing joints stay empty.")]
        public IkBone[] fingers = NewFingers();
        [Tooltip("Direction the palm faces in the reference pose, in character space. A T pose has palms down.")]
        public Vector3 palmNormal = Vector3.down;

        public static IkBone[] NewFingers()
        {
            var f = new IkBone[15];
            for (int i = 0; i < f.Length; i++) f[i] = IkBone.None;
            return f;
        }
    }

    [Serializable]
    public sealed class IkFoot
    {
        public string name = "Foot";
        [Tooltip("Name of the leg chain.")] public string leg = "";
        public IkBone toe = IkBone.None;
        [Tooltip("meters from the ankle to the sole. 0 = the height of the ankle above the character root in the reference pose.")]
        public float ankleHeight;
    }

    [Serializable]
    public sealed class IkAim
    {
        public string name = "Look";
        [Tooltip("Base to tip: neck, then head. The last bone is the one that looks.")] public List<IkBone> bones = new List<IkBone>();
        [Tooltip("Share of the turn each bone takes.")] public List<float> weights = new List<float>();
        [Range(0, 180)] public float maxAngle = 80f;
    }

    /// <summary>
    /// An IK rig: the chains, hands, feet and aim chains of one skeleton, by Mecanim bone or by path. The humanoid
    /// preset is the default. Chain names match the retargeting rig templates (LeftArm, RightArm, LeftLeg, RightLeg)
    /// so a rig made for retargeting can be imported with <c>AgesIkProfile.ImportChains</c> in the editor.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/IK/IK Rig", fileName = "IK Rig", order = 330)]
    [UnityEngine.Icon("Packages/com.twest.ages.ik/Editor/Icons/AgesIkAsset.png")]
    public sealed class AgesIkProfile : ScriptableObject
    {
        public List<IkChain> chains = new List<IkChain>();
        public List<IkHand> hands = new List<IkHand>();
        public List<IkFoot> feet = new List<IkFoot>();
        public List<IkAim> aims = new List<IkAim>();
        [Tooltip("Off: the skeleton as it stands when the rig is built is the reference pose (arms out or down, the default import pose). " +
                 "On: a Mecanim humanoid is first put into the muscle-zero pose. That pose can differ from the imported T-pose; use it only when the skeleton is not in a rest pose at start.")]
        public bool useMuscleZeroPose;
        [Tooltip("The pelvis: foot placement moves it and everything above it.")] public IkBone pelvis = IkBone.Of(HumanBodyBones.Hips);
        [Tooltip("Bones the full-body solver may move. Empty = none.")] public List<IkBone> fullBody = new List<IkBone>();

        public const string LeftArm = "LeftArm", RightArm = "RightArm", LeftLeg = "LeftLeg", RightLeg = "RightLeg";

        public int FindChain(string chain) => chains.FindIndex(c => c.name == chain);
        public int FindHand(string hand) => hands.FindIndex(h => h.name == hand);

        /// <summary>The standard Mecanim humanoid: two arms, two legs, two hands with fingers, two feet, head look-at and a full-body set.</summary>
        public static AgesIkProfile CreateHumanoid()
        {
            var p = CreateInstance<AgesIkProfile>();
            p.name = "Humanoid IK Rig";
            p.FillHumanoid();
            return p;
        }

        public void FillHumanoid()
        {
            chains.Clear(); hands.Clear(); feet.Clear(); aims.Clear(); fullBody.Clear();
            Chain(LeftArm, HumanBodyBones.LeftUpperArm, HumanBodyBones.LeftLowerArm, HumanBodyBones.LeftHand, false);
            Chain(RightArm, HumanBodyBones.RightUpperArm, HumanBodyBones.RightLowerArm, HumanBodyBones.RightHand, false);
            Chain(LeftLeg, HumanBodyBones.LeftUpperLeg, HumanBodyBones.LeftLowerLeg, HumanBodyBones.LeftFoot, true);
            Chain(RightLeg, HumanBodyBones.RightUpperLeg, HumanBodyBones.RightLowerLeg, HumanBodyBones.RightFoot, true);
            Hand("LeftHand", LeftArm, HumanBodyBones.LeftThumbProximal);
            Hand("RightHand", RightArm, HumanBodyBones.RightThumbProximal);
            feet.Add(new IkFoot { name = "LeftFoot", leg = LeftLeg, toe = IkBone.Of(HumanBodyBones.LeftToes) });
            feet.Add(new IkFoot { name = "RightFoot", leg = RightLeg, toe = IkBone.Of(HumanBodyBones.RightToes) });
            var look = new IkAim { name = "Head", maxAngle = 80f };
            look.bones.Add(IkBone.Of(HumanBodyBones.Neck)); look.weights.Add(0.4f);
            look.bones.Add(IkBone.Of(HumanBodyBones.Head)); look.weights.Add(0.6f);
            aims.Add(look);
            pelvis = IkBone.Of(HumanBodyBones.Hips);
            foreach (var b in new[]
            {
                HumanBodyBones.Hips, HumanBodyBones.Spine, HumanBodyBones.Chest, HumanBodyBones.UpperChest, HumanBodyBones.Neck, HumanBodyBones.Head,
                HumanBodyBones.LeftUpperArm, HumanBodyBones.LeftLowerArm, HumanBodyBones.LeftHand,
                HumanBodyBones.RightUpperArm, HumanBodyBones.RightLowerArm, HumanBodyBones.RightHand,
                HumanBodyBones.LeftUpperLeg, HumanBodyBones.LeftLowerLeg, HumanBodyBones.LeftFoot,
                HumanBodyBones.RightUpperLeg, HumanBodyBones.RightLowerLeg, HumanBodyBones.RightFoot,
            })
                fullBody.Add(IkBone.Of(b));
        }

        void Chain(string name, HumanBodyBones root, HumanBodyBones mid, HumanBodyBones end, bool leg) =>
            chains.Add(new IkChain { name = name, root = IkBone.Of(root), mid = IkBone.Of(mid), end = IkBone.Of(end), leg = leg });

        void Hand(string name, string arm, HumanBodyBones thumbProximal)
        {
            // HumanBodyBones lists each hand as thumb (3), index (3), middle (3), ring (3), little (3) in a row.
            var hand = new IkHand { name = name, arm = arm };
            for (int i = 0; i < 15; i++) hand.fingers[i] = IkBone.Of((HumanBodyBones)((int)thumbProximal + i));
            hands.Add(hand);
        }
    }
}
