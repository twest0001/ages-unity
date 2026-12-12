// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Hsm
{
    public enum ParameterType { Float, Int }
    public enum CompareOp { Less, LessOrEqual, Equal, NotEqual, GreaterOrEqual, Greater }
    public enum TransitionTrigger { Event, TasksSucceeded, TasksFailed, Condition, Timeout }
    public enum TargetKind { State, Succeed, Fail }

    /// <summary>
    /// A state tree authored as a flat list: each state names its parent. Cook()
    /// turns it into the asset blob of ages_hsm.h.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/State Machines/State Machine")]
    [Icon("Packages/com.twest.ages.hsm/Editor/Icons/StateMachineAsset.png")]
    public sealed unsafe class StateMachineAsset : ScriptableObject
    {
        [Serializable]
        public struct Parameter
        {
            [Tooltip("Parameter name that conditions and tasks refer to.")]
            public string name;
            [Tooltip("Whether the parameter holds a float or a whole number.")]
            public ParameterType type;
            [Tooltip("Starting value of the parameter.")]
            public float value;
        }

        [Serializable]
        public struct Condition
        {
            [Tooltip("Name of the parameter to test.")]
            public string parameter;
            [Tooltip("How the parameter is compared with the value below.")]
            public CompareOp op;
            [Tooltip("Value the parameter is compared against.")]
            public float value;
        }

        [Serializable]
        public struct Task
        {
            [Tooltip("Task kind: matched to an IStateTask registered under the same name.")]
            public string kind;
            [Tooltip("The task's parameters; they must be consecutive in the parameter list.")]
            public string[] parameters;
        }

        [Serializable]
        public struct Transition
        {
            [Tooltip("What fires the transition: an event, tasks succeeding, tasks failing, a condition, or a timeout.")]
            public TransitionTrigger trigger;
            [Tooltip("Event name that fires the transition, when the trigger is Event.")]
            public string eventName;
            [Tooltip("Whether the transition goes to a state or ends the machine as success or failure.")]
            public TargetKind targetKind;
            [Tooltip("Name of the state to go to, when the target is a state.")]
            public string target;
            [Tooltip("When several transitions can fire, the higher priority is taken first.")]
            public int priority;
            [Tooltip("Seconds in the state before a timeout trigger fires.")]
            public float seconds;
            [Tooltip("Conditions that must all hold for the transition to be taken.")]
            public Condition[] conditions;
        }

        [Serializable]
        public sealed class State
        {
            [Tooltip("Name of the state; transitions and children refer to it.")]
            public string name;
            [Tooltip("Empty for the root. Sibling order is selection priority.")]
            public string parent;
            [Tooltip("Pick child states in random order instead of by sibling order.")]
            public bool randomChildren;
            [Tooltip("Require every task to complete before the state completes.")]
            public bool completeAll;
            [Tooltip("Tasks that run while the state is active.")]
            public Task[] tasks;
            [Tooltip("Conditions that must all hold before the state can be entered.")]
            public Condition[] enterConditions;
            [Tooltip("Transitions that can leave this state.")]
            public Transition[] transitions;
        }

        [Tooltip("Named values that conditions and tasks read.")]
        public List<Parameter> parameters = new List<Parameter>();
        [Tooltip("All states of the machine as a flat list; each names its parent.")]
        public List<State> states = new List<State>();

        [SerializeField, HideInInspector] ulong id;
        [SerializeField, HideInInspector] byte[] cooked;
        [SerializeField, HideInInspector] string[] cookedNames;

        public ulong Id
        {
            get
            {
                if (id == 0) id = BitConverter.ToUInt64(Guid.NewGuid().ToByteArray(), 0) | 1UL;
                return id;
            }
            // Set one for content built in code: the id is part of the library's
            // saved state, so a random one would differ from run to run.
            set => id = value;
        }

        public byte[] Blob
        {
            get
            {
                if (cooked == null || cooked.Length == 0) Cook();
                return cooked;
            }
        }

        /// <summary>State names in blob order (the indices the library reports).</summary>
        public string[] StateNames
        {
            get
            {
                if (cookedNames == null || cookedNames.Length == 0) Cook();
                return cookedNames;
            }
        }

        public void Register() => HsmSystem.RegisterAsset(Id, Blob, StateNames);

        public int ParameterIndex(string name)
        {
            for (int i = 0; i < parameters.Count; i++)
                if (parameters[i].name == name) return i;
            return -1;
        }

        int Require(string parameter, string where)
        {
            int i = ParameterIndex(parameter);
            if (i < 0) throw new InvalidOperationException($"{name}: {where} uses unknown parameter '{parameter}'");
            return i;
        }

        static uint Bits(ParameterType type, float value) =>
            type == ParameterType.Int ? unchecked((uint)(int)value) : math_asuint(value);

        static uint math_asuint(float f) => *(uint*)&f;

        /// <summary>Breadth-first order: parents before children, siblings contiguous.</summary>
        List<State> Order()
        {
            var children = new Dictionary<string, List<State>>();
            var names = new HashSet<string>();
            State root = null;
            foreach (var s in states)
            {
                if (string.IsNullOrEmpty(s.name) || !names.Add(s.name))
                    throw new InvalidOperationException($"{name}: state names must be unique and not empty ('{s.name}')");
                if (string.IsNullOrEmpty(s.parent))
                {
                    if (root != null) throw new InvalidOperationException($"{name}: two root states");
                    root = s;
                }
                else
                {
                    if (!children.TryGetValue(s.parent, out var list)) children[s.parent] = list = new List<State>();
                    list.Add(s);
                }
            }
            if (root == null) throw new InvalidOperationException($"{name}: no root state");
            var order = new List<State> { root };
            for (int i = 0; i < order.Count; i++)
                if (children.TryGetValue(order[i].name, out var list)) order.AddRange(list);
            if (order.Count != states.Count)
                throw new InvalidOperationException($"{name}: some states have no path to the root");
            return order;
        }

        public byte[] Cook()
        {
            var order = Order();
            var index = new Dictionary<string, uint>();
            for (int i = 0; i < order.Count; i++) index[order[i].name] = (uint)i;

            var stateDefs = new AgesHsmStateDef[order.Count];
            var transitions = new List<AgesHsmTransitionDef>();
            var tasks = new List<AgesHsmTaskDef>();
            var conditions = new List<AgesHsmConditionDef>();

            uint AddConditions(Condition[] list, string where)
            {
                if (list == null) return 0;
                foreach (var c in list)
                {
                    int p = Require(c.parameter, where);
                    conditions.Add(new AgesHsmConditionDef
                    {
                        param = (uint)p,
                        op = AgesHsmH.AGES_HSM_OP_LT + (int)c.op,
                        type = parameters[p].type == ParameterType.Int ? AgesHsmH.AGES_HSM_TYPE_I32 : AgesHsmH.AGES_HSM_TYPE_F32,
                        constant_bits = Bits(parameters[p].type, c.value),
                    });
                }
                return (uint)list.Length;
            }

            uint nextChild = 1;
            for (int i = 0; i < order.Count; i++)
            {
                var s = order[i];
                var def = new AgesHsmStateDef
                {
                    id = AgesCore.NameId(s.name),
                    flags = (s.randomChildren ? AgesHsmH.AGES_HSM_STATE_RANDOM_CHILDREN : 0u) |
                            (s.completeAll ? AgesHsmH.AGES_HSM_STATE_COMPLETE_ALL : 0u),
                    parent = i == 0 ? AgesHsmH.AGES_HSM_NONE : index[s.parent],
                };
                uint childCount = 0;
                foreach (var other in order)
                    if (!string.IsNullOrEmpty(other.parent) && other.parent == s.name) childCount++;
                def.child_begin = childCount > 0 ? nextChild : 0;
                def.child_count = childCount;
                nextChild += childCount;

                def.task_begin = (uint)tasks.Count;
                foreach (var t in s.tasks ?? Array.Empty<Task>())
                {
                    int first = 0, count = t.parameters?.Length ?? 0;
                    if (count > 0) first = Require(t.parameters[0], $"task '{t.kind}'");
                    for (int k = 1; k < count; k++)
                        if (Require(t.parameters[k], $"task '{t.kind}'") != first + k)
                            throw new InvalidOperationException($"{name}: the parameters of task '{t.kind}' are not consecutive");
                    tasks.Add(new AgesHsmTaskDef { kind = AgesCore.NameId(t.kind), param_offset = (uint)first, param_count = (uint)count });
                }
                def.task_count = (uint)tasks.Count - def.task_begin;

                def.enter_cond_begin = (uint)conditions.Count;
                def.enter_cond_count = AddConditions(s.enterConditions, s.name);

                def.transition_begin = (uint)transitions.Count;
                foreach (var t in s.transitions ?? Array.Empty<Transition>())
                {
                    uint target = t.targetKind == TargetKind.Succeed ? AgesHsmH.AGES_HSM_TARGET_SUCCEEDED
                        : t.targetKind == TargetKind.Fail ? AgesHsmH.AGES_HSM_TARGET_FAILED
                        : index.TryGetValue(t.target ?? "", out uint found) ? found
                        : throw new InvalidOperationException($"{name}: '{s.name}' targets unknown state '{t.target}'");
                    var transition = new AgesHsmTransitionDef
                    {
                        trigger = AgesHsmH.AGES_HSM_TRIGGER_EVENT + (int)t.trigger,
                        event_id = t.trigger == TransitionTrigger.Event ? AgesCore.NameId(t.eventName) : 0,
                        cond_begin = (uint)conditions.Count,
                        target = target,
                        priority = t.priority,
                        seconds = t.trigger == TransitionTrigger.Timeout ? t.seconds : 0,
                    };
                    transition.cond_count = AddConditions(t.conditions, s.name);
                    transitions.Add(transition);
                }
                def.transition_count = (uint)transitions.Count - def.transition_begin;
                stateDefs[i] = def;
            }

            var paramDefs = new AgesHsmParamDef[parameters.Count];
            for (int i = 0; i < paramDefs.Length; i++)
                paramDefs[i] = new AgesHsmParamDef
                {
                    type = parameters[i].type == ParameterType.Int ? AgesHsmH.AGES_HSM_TYPE_I32 : AgesHsmH.AGES_HSM_TYPE_F32,
                    default_bits = Bits(parameters[i].type, parameters[i].value),
                };

            var header = new AgesHsmAssetHeader
            {
                magic = AgesHsmH.AGES_HSM_ASSET_MAGIC,
                version = AgesHsmH.AGES_HSM_ASSET_VERSION,
                header_size = (uint)sizeof(AgesHsmAssetHeader),
                state_count = (uint)stateDefs.Length,
                transition_count = (uint)transitions.Count,
                task_count = (uint)tasks.Count,
                condition_count = (uint)conditions.Count,
                param_count = (uint)paramDefs.Length,
            };
            header.total_size = (uint)(sizeof(AgesHsmAssetHeader) +
                stateDefs.Length * sizeof(AgesHsmStateDef) + transitions.Count * sizeof(AgesHsmTransitionDef) +
                tasks.Count * sizeof(AgesHsmTaskDef) + conditions.Count * sizeof(AgesHsmConditionDef) +
                paramDefs.Length * sizeof(AgesHsmParamDef));

            var blob = new byte[header.total_size];
            int at = 0;
            void Append<T>(T[] items) where T : unmanaged
            {
                if (items.Length == 0) return;
                fixed (byte* dst = &blob[at])
                fixed (T* src = items)
                    UnsafeUtility.MemCpy(dst, src, items.Length * sizeof(T));
                at += items.Length * sizeof(T);
            }
            Append(new[] { header });
            Append(stateDefs);
            Append(transitions.ToArray());
            Append(tasks.ToArray());
            Append(conditions.ToArray());
            Append(paramDefs);

            cooked = blob;
            cookedNames = order.ConvertAll(s => s.name).ToArray();
            return blob;
        }

#if UNITY_EDITOR
        void OnValidate()
        {
            string path = UnityEditor.AssetDatabase.GetAssetPath(this);
            if (!string.IsNullOrEmpty(path))
            {
                string hex = UnityEditor.AssetDatabase.AssetPathToGUID(path);
                if (hex.Length == 32)
                    id = (Convert.ToUInt64(hex.Substring(0, 16), 16) ^ Convert.ToUInt64(hex.Substring(16), 16)) | 1UL;
            }
            try { Cook(); }
            catch (InvalidOperationException e)
            {
                cooked = null;
                // A machine with no states yet is a new asset, not a mistake: say nothing until it has content.
                if (states.Count > 0) Debug.LogWarning(e.Message, this);
            }
        }
#endif
    }
}
