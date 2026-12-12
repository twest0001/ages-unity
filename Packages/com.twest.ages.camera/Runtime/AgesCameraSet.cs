// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Cameras
{
    public enum RigLayer { Base, Main, Global, Visual }
    public enum RigOrientation { Keep, ContextYawPitch, PreviousYawPitch, PreviousAbsoluteTarget, PreviousRelativeTarget }
    public enum BlendType { Pop, Linear, Smooth, Smoother, Easing, LocationRotation, Orbit }
    public enum EasingType { Linear, SineIn, SineOut, SineInOut, QuadIn, QuadOut, QuadInOut, CubicIn, CubicOut, CubicInOut, ExpoIn, ExpoOut, ExpoInOut }
    public enum FovAxis { Vertical, Horizontal }
    public enum ShakeChannel { Right, Up, Forward, Yaw, Pitch, Roll, FieldOfView }
    public enum OscillatorKind { Wave, Perlin }
    public enum ShakePlaySpace { CameraLocal, World, User }

    [Serializable]
    public sealed class BlendData
    {
        public BlendType type = BlendType.Smooth;
        public EasingType easing = EasingType.CubicInOut;
        [Tooltip("Location/rotation blend: location easing. Orbit blend: the driving blend type")] public int subLocation;
        [Tooltip("Location/rotation blend: rotation easing")] public int subRotation;
        [Tooltip("seconds")] [Min(0)] public float duration = 0.5f;
        public bool reverse;

        public AgesCameraBlend Cook() => new AgesCameraBlend
        {
            type = (int)type, easing = (int)easing, sub_location = subLocation, sub_rotation = subRotation,
            duration = duration, flags = reverse ? AgesCameraH.AGES_CAMERA_BLEND_REVERSE : 0u,
        };
    }

    [Serializable]
    public sealed class TransitionData
    {
        [Tooltip("Empty = any")] public string fromRig, toRig, fromTag, toTag;
        public bool freezePrevious;
        public bool overrideOrientation;
        public RigOrientation orientation;
        public BlendData blend = new BlendData();
    }

    [Serializable]
    public sealed class RigData
    {
        public string name = "Rig";
        public RigLayer layer = RigLayer.Main;
        public RigOrientation orientation = RigOrientation.PreviousYawPitch;
        [Tooltip("At most 4")] public List<string> tags = new List<string>();
        [SerializeReference] public List<CameraNodeData> nodes = new List<CameraNodeData>();
        public List<TransitionData> enterTransitions = new List<TransitionData>();
        public List<TransitionData> exitTransitions = new List<TransitionData>();
    }

    [Serializable]
    public struct OscillatorData
    {
        public ShakeChannel channel;
        public OscillatorKind kind;
        [Tooltip("metres, or degrees for rotation and field of view")] public float amplitude;
        [Tooltip("Hz")] public float frequency;
        public bool randomStart;
    }

    [Serializable]
    public sealed class ShakeData
    {
        public string name = "Shake";
        public ShakePlaySpace playSpace;
        [Tooltip("seconds; 0 = until stopped")] public float duration = 0.4f;
        [Tooltip("seconds")] public float blendIn = 0.05f, blendOut = 0.2f;
        public bool singleInstance = true;
        public List<OscillatorData> oscillators = new List<OscillatorData>();
    }

    [Serializable]
    public struct RuleData
    {
        public int priority;
        [Tooltip("Empty = no condition")] public string requiredTag, blockedTag, boolVariable;
        public string rig;
    }

    [CreateAssetMenu(menuName = "AGES/Camera/Camera Set", fileName = "CameraSet")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesCameraSet : ScriptableObject
    {
        public List<RigData> rigs = new List<RigData>();
        public List<TransitionData> sharedTransitions = new List<TransitionData>();
        public List<ShakeData> shakes = new List<ShakeData>();
        public List<RuleData> rules = new List<RuleData>();
        public string defaultRig = "Rig";
        public FovAxis fovAxis;
        [SerializeField, HideInInspector] ulong assetId;

        public ulong AssetId => assetId != 0 ? assetId : (assetId = Hash(Guid.NewGuid().ToString("N")));

        /// <summary>Raised after an edit, so a running world registers the set again.</summary>
        public static event Action<AgesCameraSet> Changed;

        static ulong Hash(string text)
        {
            ulong h = 14695981039346656037UL;
            foreach (char c in text) h = unchecked((h ^ c) * 1099511628211UL);
            return h == 0 ? 1 : h;
        }

        void OnValidate()
        {
#if UNITY_EDITOR
            // The GUID differs between duplicates, so a copied asset gets its own id.
            string guid = UnityEditor.AssetDatabase.AssetPathToGUID(UnityEditor.AssetDatabase.GetAssetPath(this));
            if (!string.IsNullOrEmpty(guid)) assetId = Hash(guid);
#endif
            Changed?.Invoke(this);
        }

        static uint Id(string name) => string.IsNullOrEmpty(name) ? 0u : AgesCore.NameId(name);

        static AgesCameraTransition Cook(TransitionData t)
        {
            uint flags = t.freezePrevious ? AgesCameraH.AGES_CAMERA_TRANSITION_FREEZE_PREVIOUS : 0u;
            if (t.overrideOrientation) flags |= AgesCameraH.AGES_CAMERA_TRANSITION_OVERRIDE_ORIENT;
            return new AgesCameraTransition
            {
                from_rig = Id(t.fromRig), to_rig = Id(t.toRig), from_tag = Id(t.fromTag), to_tag = Id(t.toTag),
                flags = flags, initial_orientation = (int)t.orientation, blend = t.blend.Cook(),
            };
        }

        /// <summary>Cooks the set with the library's set_cook. Main thread only. Throws AgesException on invalid data.</summary>
        public byte[] Cook()
        {
            var handle = CameraSystem.Handle;
            handle.Open();
            handle.Complete();

            var cookedRigs = new List<AgesCameraRig>();
            var nodes = new List<AgesCameraNode>();
            var transitions = new List<AgesCameraTransition>();
            foreach (var rig in rigs)
            {
                AgesCameraRig r = default;
                r.name = Id(rig.name);
                r.layer = (int)rig.layer;
                r.initial_orientation = (int)rig.orientation;
                r.first_node = (uint)nodes.Count;
                foreach (var node in rig.nodes)
                    if (node != null && node.enabled) nodes.Add(node.Cook());
                r.node_count = (uint)nodes.Count - r.first_node;
                r.first_enter = (uint)transitions.Count;
                foreach (var t in rig.enterTransitions) transitions.Add(Cook(t));
                r.enter_count = (uint)rig.enterTransitions.Count;
                r.first_exit = (uint)transitions.Count;
                foreach (var t in rig.exitTransitions) transitions.Add(Cook(t));
                r.exit_count = (uint)rig.exitTransitions.Count;
                r.tag_count = (uint)Math.Min(rig.tags.Count, 4);
                for (int i = 0; i < r.tag_count; i++) r.tags[i] = Id(rig.tags[i]);
                cookedRigs.Add(r);
            }
            uint firstShared = (uint)transitions.Count;
            foreach (var t in sharedTransitions) transitions.Add(Cook(t));

            var cookedShakes = new List<AgesCameraShakeDesc>();
            var oscillators = new List<AgesCameraOscillator>();
            foreach (var shake in shakes)
            {
                uint first = (uint)oscillators.Count;
                foreach (var o in shake.oscillators)
                {
                    bool angle = o.channel >= ShakeChannel.Yaw;
                    oscillators.Add(new AgesCameraOscillator
                    {
                        channel = (int)o.channel, kind = (int)o.kind,
                        amplitude = angle ? CameraNodeData.Rad(o.amplitude) : o.amplitude, frequency = o.frequency,
                        initial_offset = o.randomStart ? AgesCameraH.AGES_CAMERA_OSC_START_RANDOM : AgesCameraH.AGES_CAMERA_OSC_START_ZERO,
                    });
                }
                cookedShakes.Add(new AgesCameraShakeDesc
                {
                    name = Id(shake.name), first_oscillator = first, oscillator_count = (uint)oscillators.Count - first,
                    play_space = (int)shake.playSpace, duration = shake.duration, blend_in = shake.blendIn, blend_out = shake.blendOut,
                    flags = shake.singleInstance ? AgesCameraH.AGES_CAMERA_SHAKE_SINGLE_INSTANCE : 0u,
                });
            }

            var cookedRules = new List<AgesCameraRule>();
            foreach (var rule in rules)
                cookedRules.Add(new AgesCameraRule
                {
                    priority = rule.priority, required_tag = Id(rule.requiredTag), blocked_tag = Id(rule.blockedTag),
                    variable = Id(rule.boolVariable), rig = Id(rule.rig),
                });

            var rigArray = cookedRigs.ToArray();
            var nodeArray = nodes.ToArray();
            var transitionArray = transitions.ToArray();
            var shakeArray = cookedShakes.ToArray();
            var oscillatorArray = oscillators.ToArray();
            var ruleArray = cookedRules.ToArray();

            var stream = new MemoryStream();
            var pin = GCHandle.Alloc(stream);
            try
            {
                var writer = new AgesWriter
                {
                    user = (void*)GCHandle.ToIntPtr(pin),
                    write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                };
                fixed (AgesCameraRig* pr = rigArray)
                fixed (AgesCameraNode* pn = nodeArray)
                fixed (AgesCameraTransition* pt = transitionArray)
                fixed (AgesCameraShakeDesc* ps = shakeArray)
                fixed (AgesCameraOscillator* po = oscillatorArray)
                fixed (AgesCameraRule* pu = ruleArray)
                {
                    var desc = new AgesCameraSetDesc
                    {
                        size = (uint)sizeof(AgesCameraSetDesc), version = AgesCameraH.AGES_CAMERA_SET_DESC_VERSION,
                        rigs = pr, nodes = pn, transitions = pt, shakes = ps, oscillators = po, rules = pu,
                        rig_count = (uint)rigArray.Length, node_count = (uint)nodeArray.Length,
                        transition_count = (uint)transitionArray.Length, shake_count = (uint)shakeArray.Length,
                        oscillator_count = (uint)oscillatorArray.Length, rule_count = (uint)ruleArray.Length,
                        first_shared_transition = firstShared, shared_transition_count = (uint)sharedTransitions.Count,
                        default_rig = Id(defaultRig), fov_axis = (int)fovAxis,
                    };
                    AgesCore.Check(handle.Api.set_cook(handle.Context, &desc, &writer), $"set_cook({name})");
                }
                return stream.ToArray();
            }
            finally { pin.Free(); }
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }
    }
}
