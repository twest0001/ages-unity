// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>
    /// Records a GameObject that no netcode source covers (or extra state of one):
    /// its world transform, bound fields, codec components and Animator parameters.
    /// A ReplayRecordableSource on the recorder picks these up. On a playback proxy
    /// the same component restores the values.
    /// </summary>
    [AddComponentMenu("AGES/Replay/Replay Recordable")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayRecordable.png")]
    [HelpURL(ReplayDocs.Url)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // scratch buffer and live list outlive Play mode entry
    public sealed class ReplayRecordable : MonoBehaviour, IReplayChannelReceiver
    {
        [Tooltip("Identifies what this is (baked from the prefab asset). The proxy catalog maps it to a proxy.")]
        public ulong classKey;

        [Tooltip("Fields and properties of components on this object that are recorded.")]
        public List<ReplayChannelBinding> bindings = new List<ReplayChannelBinding>();

        [Tooltip("Record every parameter of this Animator (floats, ints, bools).")]
        public Animator animator;

        public const string AnimatorChannel = "animator";

        static readonly List<ReplayRecordable> s_Live = new List<ReplayRecordable>();
        static ulong s_NextInstance = 1;

        /// <summary>Recordables currently enabled (proxies excluded).</summary>
        public static IReadOnlyList<ReplayRecordable> Live => s_Live;

        /// <summary>Stable key of this object while it lives. The high bit keeps it apart from network ids.</summary>
        public ulong Key { get; private set; }

        List<ReplayValueAccessor> _accessors;

        void OnEnable()
        {
            if (TryGetComponent<ReplayProxy>(out _)) return; // a playback proxy is not recorded again
            if (Key == 0) Key = (1UL << 63) | s_NextInstance++;
            s_Live.Add(this);
        }

        void OnDisable() => s_Live.Remove(this);

        /// <summary>The class key actually used: the baked one, else a hash of the object's scene path.</summary>
        public ulong EffectiveClassKey
        {
            get
            {
                if (classKey != 0) return classKey;
                string path = name.Replace("(Clone)", "");
                for (var t = transform.parent; t != null; t = t.parent) path = t.name + "/" + path;
                return Hash(path);
            }
        }

        public static ulong Hash(string text)
        {
            ulong h = 14695981039346656037UL;
            foreach (char c in text ?? "") h = unchecked((h ^ c) * 1099511628211UL);
            return h == 0 ? 1 : h;
        }

        /// <summary>The value channels after the transform, in channel order.</summary>
        public IReadOnlyList<ReplayValueAccessor> Accessors
        {
            get
            {
                if (_accessors != null) return _accessors;
                _accessors = new List<ReplayValueAccessor>();
                foreach (var b in bindings)
                {
                    if (ReplayValueAccessor.Check(b, out _) is string why)
                    {
                        Debug.LogWarning($"[ages:replay] {name}: binding '{b.ChannelName}' skipped: {why}", this);
                        continue;
                    }
                    _accessors.Add(ReplayValueAccessor.For(b));
                }
                foreach (var c in GetComponents<MonoBehaviour>())
                {
                    var codec = c == null ? null : ReplayValueAccessor.ForCodec(c);
                    if (codec != null) _accessors.Add(codec);
                }
                return _accessors;
            }
        }

        public AnimatorControllerParameter[] AnimatorParameters =>
            animator != null && animator.runtimeAnimatorController != null ? animator.parameters : Array.Empty<AnimatorControllerParameter>();

        /// <summary>Channel 0 is the transform; then the accessors; then the animator block.</summary>
        public ReplayChannelLayout BuildLayout()
        {
            var layout = new ReplayChannelLayout();
            layout.Add(ReplayChannel.Transform());
            foreach (var a in Accessors) layout.Add(ReplayChannel.Bytes(a.Name, a.Size, a.Interp));
            int n = AnimatorParameters.Length;
            if (n > 0) layout.Add(ReplayChannel.Bytes(AnimatorChannel, n * 4, ReplayInterp.Float32));
            return layout;
        }

        public unsafe void OnReplayChannel(uint channel, ReadOnlySpan<byte> data)
        {
            if (channel == AgesCore.NameId(AnimatorChannel))
            {
                ApplyAnimator(data);
                return;
            }
            foreach (var a in Accessors)
            {
                if (AgesCore.NameId(a.Name) != channel || a.Size != data.Length) continue;
                fixed (byte* p = data) a.Write(p);
                return;
            }
        }

        unsafe void ApplyAnimator(ReadOnlySpan<byte> data)
        {
            var parameters = AnimatorParameters;
            fixed (byte* p = data)
                for (int i = 0; i < parameters.Length && i * 4 + 4 <= data.Length; i++)
                {
                    float v = *(float*)(p + i * 4);
                    var parameter = parameters[i];
                    if (parameter.type == AnimatorControllerParameterType.Float) animator.SetFloat(parameter.nameHash, v);
                    else if (parameter.type == AnimatorControllerParameterType.Int) animator.SetInteger(parameter.nameHash, Mathf.RoundToInt(v));
                    else if (parameter.type == AnimatorControllerParameterType.Bool) animator.SetBool(parameter.nameHash, v > 0.5f);
                }
        }

#if UNITY_EDITOR
        void OnValidate()
        {
            var source = UnityEditor.PrefabUtility.GetCorrespondingObjectFromOriginalSource(gameObject);
            string path = source != null ? UnityEditor.AssetDatabase.GetAssetPath(source)
                : UnityEditor.PrefabUtility.IsPartOfPrefabAsset(gameObject) ? UnityEditor.AssetDatabase.GetAssetPath(gameObject) : null;
            if (!string.IsNullOrEmpty(path)) classKey = Hash(UnityEditor.AssetDatabase.AssetPathToGUID(path));
        }
#endif
    }
}
