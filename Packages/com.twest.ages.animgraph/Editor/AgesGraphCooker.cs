// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.Anim;
using UnityEditor;
using UnityEngine;

namespace Ages.AnimGraph.EditorTools
{
    /// <summary>Cooks blend profiles, blend spaces, montages and graphs with the native library.</summary>
    public static unsafe class AgesGraphCooker
    {
        const int MaxDiagnostics = 64;

        // The shared cooker cooks dependencies by type, so our types must be known to it.
        [InitializeOnLoadMethod]
        static void RegisterCookers()
        {
            foreach (var type in new[] { typeof(AgesBlendProfile), typeof(AgesBlendSpace), typeof(AgesMontage), typeof(AgesAnimGraph) })
                Ages.Anim.EditorTools.AgesCooker.RegisterCooker(type, asset =>
                {
                    if (!Cook(asset)) throw new InvalidOperationException(asset.CookError);
                });
        }

        /// <summary>Cooks one asset (and anything uncooked it uses). Returns false and records the error on failure.</summary>
        public static bool Cook(AgesCookedAsset asset)
        {
            try
            {
                byte[] blob;
                switch (asset)
                {
                    case AgesBlendProfile p: blob = CookProfile(p); break;
                    case AgesBlendSpace s: blob = CookSpace(s); break;
                    case AgesMontage m: blob = CookMontage(m); break;
                    case AgesAnimGraph g: blob = CookGraph(g); break;
                    default: return false;
                }
                string guid = AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(asset));
                asset.SetCooked(blob, AgesCookedAsset.IdFromString(guid));
                EditorUtility.SetDirty(asset);
                return true;
            }
            catch (Exception e)
            {
                asset.SetCookError(e.Message);
                EditorUtility.SetDirty(asset);
                Debug.LogError($"[ages] {asset.name}: {e.Message}", asset);
                return false;
            }
        }

        static SystemHandle<AgesAnimgraphApi> Need(AgesSkeleton skeleton, IEnumerable<AgesCookedAsset> used)
        {
            if (skeleton == null) throw new InvalidOperationException("no skeleton");
            var handle = AgesAnimGraphLibrary.Handle;
            AgesAssets.Register(handle, skeleton);
            foreach (var a in used)
            {
                if (a == null) continue;
                if (!a.IsCooked && a is not (AgesSkeleton or AgesClip) && !Cook(a))
                    throw new InvalidOperationException($"{a.name} failed to cook");
                AgesAssets.Register(handle, a);
            }
            return handle;
        }

        static uint Name(string text) => string.IsNullOrEmpty(text) ? 0 : AgesCore.NameId(text);

        static int Bone(AgesSkeleton skeleton, string bone)
        {
            int i = skeleton.FindBone(bone);
            if (i < 0) throw new InvalidOperationException($"no bone named '{bone}'");
            return i;
        }

        static byte[] CookProfile(AgesBlendProfile profile)
        {
            var handle = Need(profile.skeleton, Array.Empty<AgesCookedAsset>());
            var bones = profile.entries.Select(e => Bone(profile.skeleton, e.bone)).ToArray();
            var factors = profile.entries.Select(e => e.factor).ToArray();
            ulong skeleton = profile.skeleton.Id;
            fixed (int* b = bones)
            fixed (float* f = factors)
            {
                var desc = new AgesBlendProfileDesc
                {
                    size = (uint)sizeof(AgesBlendProfileDesc),
                    version = AgesAnimgraphH.AGES_BLEND_PROFILE_DESC_VERSION,
                    mode = (int)profile.mode,
                    entry_count = (uint)bones.Length,
                    bones = b,
                    factors = f,
                };
                return AgesCook.Run("blend_profile_cook", writer =>
                {
                    var d = desc;
                    return handle.Api.blend_profile_cook(handle.Context, skeleton, &d, writer);
                });
            }
        }

        static AgesBlendAxis Axis(AgesBlendSpace.Axis a) => new AgesBlendAxis
        {
            min_value = a.min,
            max_value = a.max,
            smoothing_time = a.smoothingTime,
            snap_divisions = a.snapDivisions,
            flags = a.wrap ? AgesAnimgraphH.AGES_BLEND_AXIS_WRAP : 0u,
        };

        static byte[] CookSpace(AgesBlendSpace space)
        {
            var handle = Need(space.skeleton, space.samples.Select(s => (AgesCookedAsset)s.clip));
            var samples = space.samples.Select(s => new AgesBlendSample
            {
                clip = s.clip != null ? s.clip.Id : 0,
                x = s.position.x,
                y = s.position.y,
                rate = s.rate,
            }).ToArray();
            ulong skeleton = space.skeleton.Id;
            fixed (AgesBlendSample* s = samples)
            {
                var desc = new AgesBlendSpaceDesc
                {
                    size = (uint)sizeof(AgesBlendSpaceDesc),
                    version = AgesAnimgraphH.AGES_BLEND_SPACE_DESC_VERSION,
                    dimensions = (uint)space.dimensions,
                    flags = space.aimOffset ? AgesAnimgraphH.AGES_BLEND_SPACE_AIM_OFFSET : 0u,
                    axis_x = Axis(space.axisX),
                    axis_y = Axis(space.axisY),
                    weight_speed = space.weightSpeed,
                    sample_count = (uint)samples.Length,
                    samples = s,
                };
                return AgesCook.Run("blend_space_cook", writer =>
                {
                    var d = desc;
                    return handle.Api.blend_space_cook(handle.Context, skeleton, &d, writer);
                });
            }
        }

        static byte[] CookMontage(AgesMontage montage)
        {
            var used = montage.segments.Select(s => (AgesCookedAsset)s.clip)
                .Append(montage.blendInProfile).Append(montage.blendOutProfile);
            var handle = Need(montage.skeleton, used);
            var slots = montage.slots.Select(Name).ToArray();
            var segments = montage.segments.Select(s => new AgesMontageSegment
            {
                clip = s.clip != null ? s.clip.Id : 0,
                slot_track = (uint)Mathf.Max(0, s.slot),
                loop_count = (uint)Mathf.Max(1, s.loops),
                start_time = s.startTime,
                clip_start = s.clipStart,
                clip_end = s.clipEnd,
                rate = s.rate == 0f ? 1f : s.rate,
            }).ToArray();
            var ordered = montage.sections.OrderBy(s => s.startTime).ToList();
            var sections = ordered.Select(s => new AgesMontageSection
            {
                name_id = Name(s.name),
                start_time = s.startTime,
                next_section = string.IsNullOrEmpty(s.next) ? -1 : ordered.FindIndex(o => o.name == s.next),
            }).ToArray();
            var events = montage.events.Select(e => new AgesClipEvent
            {
                start_time = e.startTime,
                end_time = Mathf.Max(e.startTime, e.endTime),
                kind = e.endTime > e.startTime ? AgesAnimTypesH.AGES_CLIP_EVENT_WINDOW : AgesAnimTypesH.AGES_CLIP_EVENT_MARKER,
                name_id = Name(e.name),
            }).ToArray();
            ulong skeleton = montage.skeleton.Id;
            fixed (uint* slotIds = slots)
            fixed (AgesMontageSegment* seg = segments)
            fixed (AgesMontageSection* sec = sections)
            fixed (AgesClipEvent* ev = events)
            {
                var desc = new AgesMontageDesc
                {
                    size = (uint)sizeof(AgesMontageDesc),
                    version = AgesAnimgraphH.AGES_MONTAGE_DESC_VERSION,
                    flags = (montage.holdAtEnd ? AgesAnimgraphH.AGES_MONTAGE_NO_AUTO_BLEND_OUT : 0u) |
                            (montage.rootMotion ? AgesAnimgraphH.AGES_MONTAGE_ROOT_MOTION : 0u),
                    slot_track_count = (uint)slots.Length,
                    segment_count = (uint)segments.Length,
                    section_count = (uint)sections.Length,
                    event_count = (uint)events.Length,
                    group_name_id = Name(montage.group),
                    slot_name_ids = slotIds,
                    segments = seg,
                    sections = sec,
                    events = ev,
                    blend_in_profile = montage.blendInProfile != null ? montage.blendInProfile.Id : 0,
                    blend_out_profile = montage.blendOutProfile != null ? montage.blendOutProfile.Id : 0,
                    blend_in_time = montage.blendInTime,
                    blend_out_time = montage.blendOutTime,
                    blend_in_ease = montage.blendInEase,
                    blend_out_ease = montage.blendOutEase,
                    blend_out_trigger_time = montage.blendOutTriggerTime,
                };
                return AgesCook.Run("montage_cook", writer =>
                {
                    var d = desc;
                    return handle.Api.montage_cook(handle.Context, skeleton, &d, writer);
                });
            }
        }

        static byte[] CookGraph(AgesAnimGraph graph)
        {
            var used = new List<AgesCookedAsset>();
            graph.CollectDependencies(used);
            var handle = Need(graph.skeleton, used);

            var paramNames = graph.parameters.Select(p => p.name).ToList();
            int Param(string name)
            {
                if (string.IsNullOrEmpty(name)) return -1;
                int i = paramNames.IndexOf(name);
                if (i < 0) throw new InvalidOperationException($"no parameter named '{name}'");
                return i;
            }

            var parameters = graph.parameters.Select(p => new AgesAgParam
            {
                name_id = Name(p.name), type = (int)p.type, default_value = p.defaultValue,
            }).ToArray();
            var inputs = new List<int>();
            var ints = new List<int>();
            var floats = new List<float>();
            var nodes = new AgesAgNode[graph.nodes.Count];
            for (int i = 0; i < nodes.Length; i++)
            {
                var n = graph.nodes[i];
                var node = new AgesAgNode
                {
                    kind = (int)n.kind,
                    flags = (uint)n.flags,
                    first_input = (uint)inputs.Count,
                    input_count = (uint)n.inputs.Length,
                    name_id = Name(n.name),
                    sync_role = (uint)n.syncRole,
                };
                inputs.AddRange(n.inputs);
                for (int k = 0; k < 4; k++)
                {
                    node.@params[k] = k < n.parameters.Length ? Param(n.parameters[k]) : -1;
                    node.values[k] = n.values[k];
                }
                if (n.kind == AgesAnimGraph.NodeKind.Clip && n.clip != null) node.asset = n.clip.Id;
                if (n.kind == AgesAnimGraph.NodeKind.BlendSpace && n.blendSpace != null) node.asset = n.blendSpace.Id;
                if (n.kind == AgesAnimGraph.NodeKind.BlendList && n.blendProfile != null) node.asset = n.blendProfile.Id;

                // The pool range a kind reads starts at extra_first in both pools it uses.
                int first = Mathf.Max(ints.Count, floats.Count);
                void Ints(IEnumerable<int> values)
                {
                    while (ints.Count < first) ints.Add(0);
                    ints.AddRange(values);
                }
                void Floats(IEnumerable<float> values)
                {
                    while (floats.Count < first) floats.Add(0f);
                    floats.AddRange(values);
                }
                switch (n.kind)
                {
                    case AgesAnimGraph.NodeKind.StateMachine:
                        node.extra_first = (uint)n.machine;
                        break;
                    case AgesAnimGraph.NodeKind.BlendMulti:
                    case AgesAnimGraph.NodeKind.LayeredPerBone:
                        int count = n.inputs.Length - (n.kind == AgesAnimGraph.NodeKind.LayeredPerBone ? 1 : 0);
                        node.extra_first = (uint)first;
                        Ints(Enumerable.Range(0, Mathf.Max(0, count))
                            .Select(k => k < n.weightParameters.Length ? Param(n.weightParameters[k]) : -1));
                        break;
                    case AgesAnimGraph.NodeKind.BlendList:
                        node.extra_first = (uint)first;
                        Floats(Enumerable.Range(0, n.inputs.Length).Select(k => k < n.blendTimes.Length ? n.blendTimes[k] : 0.2f));
                        break;
                    case AgesAnimGraph.NodeKind.BoneModify:
                    case AgesAnimGraph.NodeKind.TwoBoneIK:
                    case AgesAnimGraph.NodeKind.LookAt:
                        node.extra_first = (uint)first;
                        Ints(new[] { Bone(graph.skeleton, n.bone) });
                        if (n.kind != AgesAnimGraph.NodeKind.BoneModify)
                        {
                            Floats(new[] { n.vector.x, n.vector.y, n.vector.z });
                            if (n.kind == AgesAnimGraph.NodeKind.LookAt) Floats(new[] { n.vector.w });
                        }
                        break;
                }
                nodes[i] = node;
            }

            var machines = new List<AgesAgMachine>();
            var states = new List<AgesAgState>();
            var transitions = new List<AgesAgTransition>();
            var conditions = new List<AgesAgCondition>();
            foreach (var m in graph.machines)
            {
                machines.Add(new AgesAgMachine
                {
                    name_id = Name(m.name),
                    first_state = (uint)states.Count,
                    state_count = (uint)m.states.Count,
                    entry_state = (uint)m.entryState,
                    max_transitions_per_frame = (uint)m.maxTransitionsPerFrame,
                    flags = (m.keepStateWhenNotRelevant ? AgesAnimgraphH.AGES_AG_MACHINE_NO_RESET : 0u) |
                            (m.explicitInterrupt ? AgesAnimgraphH.AGES_AG_MACHINE_EXPLICIT_INTERRUPT : 0u) |
                            (m.advanceBlendsFirst ? AgesAnimgraphH.AGES_AG_MACHINE_ADVANCE_FIRST : 0u) |
                            (m.blendOnFirstUpdate ? AgesAnimgraphH.AGES_AG_MACHINE_BLEND_ON_FIRST : 0u),
                });
                foreach (var s in m.states)
                {
                    states.Add(new AgesAgState
                    {
                        name_id = Name(s.name),
                        output_node = s.outputNode,
                        first_transition = (uint)transitions.Count,
                        transition_count = (uint)s.transitions.Count,
                        flags = (uint)s.flags,
                    });
                    foreach (var t in s.transitions)
                    {
                        transitions.Add(new AgesAgTransition
                        {
                            to_state = (uint)t.toState,
                            first_condition = (uint)conditions.Count,
                            condition_count = (uint)t.conditions.Count,
                            priority = t.priority,
                            duration = t.duration,
                            ease = t.ease,
                            flags = (uint)t.flags,
                            event_name_id = Name(t.eventName),
                            blend_profile = t.blendProfile != null ? t.blendProfile.Id : 0,
                        });
                        conditions.AddRange(t.conditions.OrderBy(c => c.group).Select(c => new AgesAgCondition
                        {
                            kind = (int)c.kind,
                            op = (int)c.op,
                            param = c.kind == AgesAnimGraph.ConditionKind.Parameter ? Param(c.parameter) : -1,
                            group = (uint)c.group,
                            value = c.value,
                            name_id = Name(c.name),
                        }));
                    }
                }
            }
            var filters = graph.boneFilters.Select(f => new AgesAgBoneFilter
            {
                node = (uint)f.node, layer = (uint)f.layer, bone = Bone(graph.skeleton, f.bone), blend_depth = f.blendDepth,
            }).ToArray();

            var machineArray = machines.ToArray();
            var stateArray = states.ToArray();
            var transitionArray = transitions.ToArray();
            var conditionArray = conditions.ToArray();
            var inputArray = inputs.ToArray();
            var intArray = ints.ToArray();
            var floatArray = floats.ToArray();
            var diagnostics = new AgesAgDiagnostic[MaxDiagnostics];
            uint diagnosticCount = 0;
            ulong skeleton = graph.skeleton.Id;
            fixed (AgesAgParam* pParams = parameters)
            fixed (AgesAgNode* pNodes = nodes)
            fixed (int* pInputs = inputArray)
            fixed (AgesAgMachine* pMachines = machineArray)
            fixed (AgesAgState* pStates = stateArray)
            fixed (AgesAgTransition* pTransitions = transitionArray)
            fixed (AgesAgCondition* pConditions = conditionArray)
            fixed (AgesAgBoneFilter* pFilters = filters)
            fixed (int* pInts = intArray)
            fixed (float* pFloats = floatArray)
            fixed (AgesAgDiagnostic* pDiagnostics = diagnostics)
            {
                var desc = new AgesAnimGraphDesc
                {
                    size = (uint)sizeof(AgesAnimGraphDesc),
                    version = AgesAnimgraphH.AGES_ANIM_GRAPH_DESC_VERSION,
                    param_count = (uint)parameters.Length,
                    node_count = (uint)nodes.Length,
                    input_count = (uint)inputArray.Length,
                    machine_count = (uint)machineArray.Length,
                    state_count = (uint)stateArray.Length,
                    transition_count = (uint)transitionArray.Length,
                    condition_count = (uint)conditionArray.Length,
                    bone_filter_count = (uint)filters.Length,
                    int_count = (uint)intArray.Length,
                    float_count = (uint)floatArray.Length,
                    @params = pParams,
                    nodes = pNodes,
                    inputs = pInputs,
                    machines = pMachines,
                    states = pStates,
                    transitions = pTransitions,
                    conditions = pConditions,
                    bone_filters = pFilters,
                    ints = pInts,
                    floats = pFloats,
                };
                AgesAgDiagnostic* report = pDiagnostics;
                uint* reported = &diagnosticCount;
                try
                {
                    return AgesCook.Run("graph_cook", writer =>
                    {
                        var d = desc;
                        return handle.Api.graph_cook(handle.Context, skeleton, &d, writer, report, MaxDiagnostics, reported);
                    });
                }
                finally
                {
                    for (int i = 0; i < Mathf.Min((int)*reported, MaxDiagnostics); i++)
                    {
                        string where = $"node {report[i].node}, machine {report[i].machine}, state {report[i].state}";
                        string text = System.Runtime.InteropServices.Marshal.PtrToStringUTF8((IntPtr)report[i].message);
                        if (report[i].severity == AgesAnimgraphH.AGES_AG_DIAG_ERROR) Debug.LogError($"[ages] {graph.name} ({where}): {text}", graph);
                        else Debug.LogWarning($"[ages] {graph.name} ({where}): {text}", graph);
                    }
                }
            }
        }
    }
}
