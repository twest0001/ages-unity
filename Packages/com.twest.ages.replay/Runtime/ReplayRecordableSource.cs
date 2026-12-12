// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>Feeds every enabled ReplayRecordable into the recorder on the same GameObject.</summary>
    [AddComponentMenu("AGES/Replay/Replay Recordable Source")]
    [RequireComponent(typeof(ReplayRecorder))]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayRecordable.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class ReplayRecordableSource : MonoBehaviour, IReplaySource
    {
        sealed class Tracked
        {
            public ReplayRecordable obj;
            public ulong key;
            public uint classIndex, slot;
            public int animatorChannel;
            public bool seen;
        }

        readonly Dictionary<ulong, Tracked> _tracked = new Dictionary<ulong, Tracked>();
        readonly List<ulong> _gone = new List<ulong>();

        void OnEnable() { } // gives the component its enable toggle

        public void BeginRecording(ReplayClassRegistry classes) => _tracked.Clear();

        public void EndRecording() => _tracked.Clear();

        public unsafe void Capture(ReplayFrameWriter frame)
        {
            foreach (var t in _tracked.Values) t.seen = false;
            foreach (var r in ReplayRecordable.Live)
            {
                bool spawned = false;
                if (!_tracked.TryGetValue(r.Key, out var t))
                {
                    var layout = r.BuildLayout();
                    ulong classKey = r.EffectiveClassKey;
                    uint classIndex = frame.Classes.Register(classKey, r.name.Replace("(Clone)", "").Trim(), layout);
                    ulong parent = 0;
                    var up = r.transform.parent != null ? r.transform.parent.GetComponentInParent<ReplayRecordable>() : null;
                    if (up != null && _tracked.ContainsKey(up.Key)) parent = up.Key;
                    t = new Tracked
                    {
                        obj = r, key = r.Key, classIndex = classIndex,
                        slot = frame.Spawn(r.Key, classIndex, 0, parent),
                        animatorChannel = layout.IndexOf(ReplayRecordable.AnimatorChannel),
                    };
                    _tracked.Add(r.Key, t);
                    spawned = true;
                }
                t.seen = true;
                Write(frame, t, spawned);
            }
            _gone.Clear();
            foreach (var t in _tracked.Values)
                if (!t.seen) _gone.Add(t.key);
            foreach (var key in _gone)
            {
                frame.Despawn(key);
                _tracked.Remove(key);
            }
        }

        static unsafe void Write(ReplayFrameWriter frame, Tracked t, bool spawned)
        {
            frame.WriteTransform(t.classIndex, 0, t.slot, ReplayFrameWriter.ToAges(t.obj.transform), spawned);
            var accessors = t.obj.Accessors;
            for (int i = 0; i < accessors.Count; i++)
            {
                var a = accessors[i];
                byte* buffer = stackalloc byte[a.Size];
                a.Read(buffer);
                frame.WriteBytes(t.classIndex, (uint)i + 1, t.slot, new ReadOnlySpan<byte>(buffer, a.Size));
            }
            if (t.animatorChannel < 0) return;
            var parameters = t.obj.AnimatorParameters;
            float* values = stackalloc float[parameters.Length];
            for (int i = 0; i < parameters.Length; i++)
            {
                var p = parameters[i];
                var animator = t.obj.animator;
                values[i] = p.type == AnimatorControllerParameterType.Float ? animator.GetFloat(p.nameHash)
                    : p.type == AnimatorControllerParameterType.Int ? animator.GetInteger(p.nameHash)
                    : p.type == AnimatorControllerParameterType.Bool && animator.GetBool(p.nameHash) ? 1f : 0f;
            }
            frame.WriteBytes(t.classIndex, (uint)t.animatorChannel, t.slot, new ReadOnlySpan<byte>(values, parameters.Length * 4));
        }
    }
}
