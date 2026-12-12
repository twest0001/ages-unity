// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.AnimGraph
{
    /// <summary>
    /// An animation graph. Nodes are listed so that every input comes before the
    /// node that takes it; the last node is the output. Enum values are the
    /// AGES_AG_* constants of ages_animgraph.h.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Animation/Anim Graph", fileName = "AnimGraph")]
    public sealed class AgesAnimGraph : AgesCookedAsset
    {
        public enum NodeKind
        {
            Output = 1, Clip, ReferencePose, ExternalPose, Blend, BlendMulti, BlendList, Additive, MakeAdditive,
            LayeredPerBone, BlendSpace, StateMachine, Slot, BoneModify, TwoBoneIK, LookAt,
        }

        [Flags] public enum NodeFlags { Loop = 1, ExplicitTime = 2, MeshSpace = 4, ResetOnRelevant = 8 }
        public enum SyncRole { CanLead, Follower, Leader }
        public enum ParamType { Float, Int, Bool, Trigger }
        public enum ConditionKind { Parameter, TimeInState, TimeLeft, FractionLeft, SlotActive, Curve }
        public enum Op { Equal, NotEqual, Less, LessOrEqual, Greater, GreaterOrEqual }
        [Flags] public enum StateFlags { Conduit = 1, ResetOnEntry = 2 }
        [Flags] public enum TransitionFlags { Automatic = 1, Inertialize = 2, Interruptible = 4, NonInterruptible = 8 }

        [Serializable]
        public struct Parameter
        {
            public string name;
            public ParamType type;
            public float defaultValue;
        }

        [Serializable]
        public sealed class Node
        {
            public NodeKind kind = NodeKind.ReferencePose;
            public NodeFlags flags;
            public int[] inputs = Array.Empty<int>();
            [Tooltip("Parameter names per slot; empty uses the constant.")] public string[] parameters = Array.Empty<string>();
            public Vector4 values;
            public AgesClip clip;
            public AgesBlendSpace blendSpace;
            public AgesBlendProfile blendProfile;
            [Tooltip("Sync group, slot or external input name.")] public string name;
            public SyncRole syncRole;
            [Tooltip("State machine nodes: index into Machines.")] public int machine;
            [Tooltip("Blend Multi and Layered: weight parameter per input or layer.")] public string[] weightParameters = Array.Empty<string>();
            [Tooltip("Blend List: seconds per input.")] public float[] blendTimes = Array.Empty<float>();
            [Tooltip("Bone controllers.")] public string bone;
            [Tooltip("Two Bone IK: pole position. Look At: aim axis (w = clamp radians).")] public Vector4 vector;
        }

        [Serializable]
        public struct Condition
        {
            public ConditionKind kind;
            public Op op;
            public string parameter;
            [Tooltip("Conditions of one group are ANDed, groups are ORed.")] public int group;
            public float value;
            [Tooltip("Slot or curve name.")] public string name;
        }

        [Serializable]
        public sealed class Transition
        {
            public int toState;
            public int priority;
            [Min(0f)] public float duration = 0.2f;
            public int ease;
            public TransitionFlags flags;
            public string eventName;
            public AgesBlendProfile blendProfile;
            public List<Condition> conditions = new List<Condition>();
        }

        [Serializable]
        public sealed class State
        {
            public string name;
            [Tooltip("-1 for a conduit.")] public int outputNode = -1;
            public StateFlags flags;
            public List<Transition> transitions = new List<Transition>();
        }

        [Serializable]
        public sealed class Machine
        {
            public string name;
            public int entryState;
            public int maxTransitionsPerFrame;
            public bool keepStateWhenNotRelevant;
            /// <summary>Earlier behaviour: only a blend whose transition is <see cref="TransitionFlags.Interruptible"/> may be interrupted.
            /// Default: any blend may be interrupted unless its transition is <see cref="TransitionFlags.NonInterruptible"/>.</summary>
            public bool explicitInterrupt;
            /// <summary>Earlier behaviour: advance the running blends before looking for transitions, so a new blend starts at zero.</summary>
            public bool advanceBlendsFirst;
            /// <summary>Blend a transition taken on the machine's first update. Default: switch at once.</summary>
            public bool blendOnFirstUpdate;
            public List<State> states = new List<State>();
        }

        [Serializable]
        public struct BoneFilter
        {
            public int node;
            public int layer;
            public string bone;
            public int blendDepth;
        }

        public AgesSkeleton skeleton;
        public List<Parameter> parameters = new List<Parameter>();
        public List<Node> nodes = new List<Node>();
        public List<Machine> machines = new List<Machine>();
        public List<BoneFilter> boneFilters = new List<BoneFilter>();

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (skeleton != null) into.Add(skeleton);
            foreach (var n in nodes)
            {
                if (n.clip != null) into.Add(n.clip);
                if (n.blendSpace != null) into.Add(n.blendSpace);
                if (n.blendProfile != null) into.Add(n.blendProfile);
            }
            foreach (var m in machines)
                foreach (var s in m.states)
                    foreach (var t in s.transitions)
                        if (t.blendProfile != null) into.Add(t.blendProfile);
        }
    }
}
