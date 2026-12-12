// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.Retarget
{
    [Serializable]
    public sealed class AgesBoneRotation
    {
        [Tooltip("Name of the bone this rotation offset applies to.")]
        public string bone;
        [Tooltip("Applied in the bone's local space on top of the reference pose.")]
        public Quaternion offset = Quaternion.identity;
    }

    /// <summary>A bind-pose correction that lines one skeleton up with the other.</summary>
    [Serializable]
    public sealed class AgesRetargetPose
    {
        [Tooltip("Name of the retarget pose.")]
        public string name = "Default";
        [Tooltip("Translation in meters added to the root in this pose.")]
        public Vector3 rootTranslationOffset;
        [Tooltip("Rotation offsets of individual bones that make up the pose.")]
        public List<AgesBoneRotation> rotations = new List<AgesBoneRotation>();
    }

    [Serializable]
    public sealed class AgesChainMapping
    {
        [AgesChain] public string targetChain;
        [AgesChain(AgesSide.Source), Tooltip("Empty = not retargeted.")] public string sourceChain;
    }

    /// <summary>How poses of one rig become poses of another.</summary>
    [CreateAssetMenu(menuName = "AGES/Retargeting and IK/Retargeter", fileName = "Retargeter", order = 311)]
    [Icon("Packages/com.twest.ages.retarget/Editor/Icons/AgesRetargeter.png")]
    public sealed class AgesRetargeter : AgesCookedAsset
    {
        public AgesRig sourceRig;
        public AgesRig targetRig;
        public List<AgesChainMapping> chainMap = new List<AgesChainMapping>();
        public List<AgesRetargetPose> sourcePoses = new List<AgesRetargetPose>();
        public List<AgesRetargetPose> targetPoses = new List<AgesRetargetPose>();
        [Min(0)] public int sourcePose;
        [Min(0)] public int targetPose;
        [SerializeReference] public List<AgesRetargetOp> ops = new List<AgesRetargetOp>();

        /// <summary>The ops' names as cooked: empty ones take the type's name, duplicates a number.</summary>
        public string[] OpNames()
        {
            var names = new string[ops.Count];
            for (int i = 0; i < ops.Count; i++)
            {
                var op = ops[i];
                string wanted = op == null ? "Missing" : string.IsNullOrEmpty(op.name) ? Words(op.GetType().Name) : op.name;
                string name = wanted;
                for (int n = 2; Array.IndexOf(names, name, 0, i) >= 0; n++) name = wanted + " " + n;
                names[i] = name;
            }
            return names;
        }

        /// <summary>"FkChainsOp" as "Fk Chains Op", the label the inspector shows.</summary>
        static string Words(string typeName)
        {
            var text = new System.Text.StringBuilder();
            for (int i = 0; i < typeName.Length; i++)
            {
                if (i > 0 && char.IsUpper(typeName[i]) && !char.IsUpper(typeName[i - 1])) text.Append(' ');
                text.Append(typeName[i]);
            }
            return text.ToString();
        }

        /// <summary>The stack a new retargeter starts with: pelvis, FK chains, IK goals, solve.</summary>
        public void AddDefaultOps()
        {
            var pelvis = new PelvisMotionOp();
            if (sourceRig != null) pelvis.sourcePelvis = sourceRig.retargetRoot;
            if (targetRig != null) pelvis.targetPelvis = targetRig.retargetRoot;
            ops.Add(pelvis);
            ops.Add(new FkChainsOp());
            // Goal ops are children of the solve that consumes their goals.
            var solve = new RunIkOp { name = "Run Ik Op" };
            ops.Add(solve);
            ops.Add(new IkChainsOp { parent = solve.name });
        }

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (sourceRig != null) into.Add(sourceRig);
            if (targetRig != null && targetRig != sourceRig) into.Add(targetRig);
            foreach (var op in ops)
                if (op is RunIkOp run && run.rig != null && !into.Contains(run.rig)) into.Add(run.rig);
        }
    }
}
