// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.Retarget
{
    [Serializable]
    public sealed class AgesRigGoal
    {
        [Tooltip("Name of the goal.")]
        public string name;
        [AgesBone] public string bone;
    }

    [Serializable]
    public sealed class AgesRigChain
    {
        [Tooltip("Name of the chain.")]
        public string name;
        [AgesBone] public string startBone;
        [AgesBone] public string endBone;
        [AgesGoal] public string goal;
    }

    /// <summary>One skeleton described for IK and retargeting: chains, goals and solvers.</summary>
    [CreateAssetMenu(menuName = "AGES/Retargeting and IK/Rig", fileName = "Rig", order = 310)]
    [Icon("Packages/com.twest.ages.retarget/Editor/Icons/AgesRig.png")]
    public sealed class AgesRig : AgesCookedAsset
    {
        public AgesSkeleton skeleton;
        [AgesBone, Tooltip("The pelvis, for retargeting.")] public string retargetRoot;
        public List<AgesRigChain> chains = new List<AgesRigChain>();
        public List<AgesRigGoal> goals = new List<AgesRigGoal>();
        [SerializeReference] public List<AgesIkSolver> solvers = new List<AgesIkSolver>();
        [AgesBone, Tooltip("Bones no solver may move.")] public List<string> excludedBones = new List<string>();

        public int FindGoal(string goalName) => goals.FindIndex(g => g.name == goalName);
        public int FindChain(string chainName) => chains.FindIndex(c => c.name == chainName);

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (skeleton != null) into.Add(skeleton);
        }
    }
}
