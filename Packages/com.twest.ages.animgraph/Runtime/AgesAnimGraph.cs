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
    [CreateAssetMenu(menuName = "AGES/Animation Graph/Anim Graph", fileName = "AnimGraph")]
    [UnityEngine.Icon("Packages/com.twest.ages.animgraph/Editor/Icons/AgesAnimgraphAsset.png")]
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
            [Tooltip("Parameter name that conditions and nodes refer to.")]
            public string name;
            [Tooltip("Value type: Float, Int, Bool, or Trigger, which fires once and resets.")]
            public ParamType type;
            [Tooltip("Value the parameter has before gameplay sets it.")]
            public float defaultValue;
        }

        [Serializable]
        public sealed class Node
        {
            [Tooltip("What this node does, such as playing a clip, blending, or running a state machine.")]
            public NodeKind kind = NodeKind.ReferencePose;
            [Tooltip("Per-node options such as looping, explicit time, mesh-space blending and reset when it becomes relevant.")]
            public NodeFlags flags;
            [Tooltip("Indexes of the earlier nodes that feed this node.")]
            public int[] inputs = Array.Empty<int>();
            [Tooltip("Parameter names per slot; empty uses the constant.")] public string[] parameters = Array.Empty<string>();
            [Tooltip("Constant values per slot, used when no parameter name is set for that slot.")]
            public Vector4 values;
            [Tooltip("Clip played by this node, for clip nodes.")]
            public AgesClip clip;
            [Tooltip("Blend space sampled by this node, for blend space nodes.")]
            public AgesBlendSpace blendSpace;
            [Tooltip("Per-bone blend factors this node uses when blending.")]
            public AgesBlendProfile blendProfile;
            [Tooltip("Sync group, slot or external input name.")] public string name;
            [Tooltip("How this node takes part in its sync group: can lead, always follow, or always lead.")]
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
            [Tooltip("What the condition tests: a parameter, time in state, time or fraction left, slot activity or a curve.")]
            public ConditionKind kind;
            [Tooltip("How the tested value is compared with the value below.")]
            public Op op;
            [Tooltip("Name of the parameter to test, for parameter conditions.")]
            public string parameter;
            [Tooltip("Conditions of one group are ANDed, groups are ORed.")] public int group;
            [Tooltip("Value the tested quantity is compared against; seconds for time conditions.")]
            public float value;
            [Tooltip("Slot or curve name.")] public string name;
        }

        [Serializable]
        public sealed class Transition
        {
            [Tooltip("Index of the state this transition leads to.")]
            public int toState;
            [Tooltip("Priority of this transition among those leaving the same state.")]
            public int priority;
            [Min(0f)] public float duration = 0.2f;
            [Tooltip("Number of the easing curve used to shape this transition's blend.")]
            public int ease;
            [Tooltip("Transition options: automatic, inertialize, interruptible or non-interruptible.")]
            public TransitionFlags flags;
            [Tooltip("Event name that can trigger this transition; empty means no event is needed.")]
            public string eventName;
            [Tooltip("Per-bone blend factors used while this transition blends.")]
            public AgesBlendProfile blendProfile;
            [Tooltip("All must hold (within an AND group) for the transition to be taken.")]
            public List<Condition> conditions = new List<Condition>();
        }

        [Serializable]
        public sealed class State
        {
            [Tooltip("Name of the state.")]
            public string name;
            [Tooltip("-1 for a conduit.")] public int outputNode = -1;
            [Tooltip("Conduit marks a state with no pose of its own; Reset On Entry restarts its output when entered.")]
            public StateFlags flags;
            [Tooltip("Transitions leaving this state.")]
            public List<Transition> transitions = new List<Transition>();
        }

        [Serializable]
        public sealed class Machine
        {
            [Tooltip("Name of the state machine.")]
            public string name;
            [Tooltip("Index of the state the machine starts in.")]
            public int entryState;
            [Tooltip("Most transitions the machine may take in one frame; 0 uses the default limit.")]
            public int maxTransitionsPerFrame;
            [Tooltip("Keep the current state while the machine is not relevant, instead of restarting at the entry state.")]
            public bool keepStateWhenNotRelevant;
            /// <summary>Earlier behaviour: only a blend whose transition is <see cref="TransitionFlags.Interruptible"/> may be interrupted.
            /// Default: any blend may be interrupted unless its transition is <see cref="TransitionFlags.NonInterruptible"/>.</summary>
            [Tooltip("Earlier behavior: only a blend whose transition is Interruptible may be interrupted. Default: any blend may be interrupted unless its transition is NonInterruptible.")]
            public bool explicitInterrupt;
            /// <summary>Earlier behaviour: advance the running blends before looking for transitions, so a new blend starts at zero.</summary>
            [Tooltip("Earlier behavior: advance the running blends before looking for transitions, so a new blend starts at zero.")]
            public bool advanceBlendsFirst;
            /// <summary>Blend a transition taken on the machine's first update. Default: switch at once.</summary>
            [Tooltip("Blend a transition taken on the machine's first update. Default: switch at once.")]
            public bool blendOnFirstUpdate;
            [Tooltip("States of the machine.")]
            public List<State> states = new List<State>();
        }

        [Serializable]
        public struct BoneFilter
        {
            [Tooltip("Index of the node this filter belongs to.")]
            public int node;
            [Tooltip("Index of the layer on that node.")]
            public int layer;
            [Tooltip("Bone where the filter starts; the layer affects this bone and its children.")]
            public string bone;
            [Tooltip("Number of bones below the filter bone over which the layer weight blends in.")]
            public int blendDepth;
        }

        [Tooltip("Skeleton whose bones this graph animates.")]
        public AgesSkeleton skeleton;
        [Tooltip("Named inputs that gameplay code sets to drive the graph.")]
        public List<Parameter> parameters = new List<Parameter>();
        [Tooltip("Graph nodes, listed so every input comes before the node that uses it; the last node is the output.")]
        public List<Node> nodes = new List<Node>();
        [Tooltip("State machines that state machine nodes refer to by index.")]
        public List<Machine> machines = new List<Machine>();
        [Tooltip("Per-bone filters that limit which bones a layer affects.")]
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
