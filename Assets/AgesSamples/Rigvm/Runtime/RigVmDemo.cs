// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Rigvm;
using UnityEngine;

namespace Ages.Samples.Rigvm
{
    /// <summary>
    /// Moves one target sphere per rig along a smooth path, hands each target to its rig graph as a control
    /// value, and measures how far the solved chain's tip is from it.
    /// </summary>
    public sealed class RigVmDemo : MonoBehaviour
    {
        public const float Seconds = 24f;

        [System.Serializable]
        public sealed class Rig
        {
            public string label;
            public RigGraph graph;
            public Transform target;
            public Transform tip;
            public Transform[] bones;
            public Vector3 centre;     // path centre, in the rig's own space (x is the chain direction)
            public Vector3 amplitude;
            public Vector3 speed;
            public float phase;
            public float tolerance;    // metres the tip may be from the target
            [System.NonSerialized] public float worst, sum;
            [System.NonSerialized] public int samples;
            [System.NonSerialized] public float[] length;
            [System.NonSerialized] public float stretch;
        }

        public Rig[] rigs;
        public Camera view;
        public readonly List<(bool ok, string what)> results = new List<(bool, string)>();
        float _clock;
        (Vector3 position, Quaternion rotation)[][] _rest;

        void Awake()
        {
            // Nothing animates these bones, so the demo puts them back in their rest pose each frame, as an Animator would.
            _rest = new (Vector3, Quaternion)[rigs.Length][];
            for (int i = 0; i < rigs.Length; i++)
            {
                _rest[i] = new (Vector3, Quaternion)[rigs[i].bones.Length];
                for (int b = 0; b < _rest[i].Length; b++)
                    _rest[i][b] = (rigs[i].bones[b].localPosition, rigs[i].bones[b].localRotation);
            }
        }

        void Update()
        {
            _clock += Time.deltaTime;
            for (int i = 0; i < rigs.Length; i++)
            {
                var r = rigs[i];
                for (int b = 0; b < r.bones.Length; b++)
                    r.bones[b].SetLocalPositionAndRotation(_rest[i][b].position, _rest[i][b].rotation);
                var p = r.centre + new Vector3(
                    r.amplitude.x * Mathf.Sin(_clock * r.speed.x + r.phase),
                    r.amplitude.y * Mathf.Sin(_clock * r.speed.y + r.phase * 1.7f),
                    r.amplitude.z * Mathf.Sin(_clock * r.speed.z + r.phase * 0.6f));
                var rigSpace = r.graph.transform;
                r.target.position = rigSpace.TransformPoint(p);
                r.graph.SetControlPosition("target", p);
            }
        }

        /// <summary>Call after a frame has been rendered (the rig system runs in LateUpdate).</summary>
        public void Measure()
        {
            if (_clock < 0.5f) return;
            foreach (var r in rigs)
            {
                float d = Vector3.Distance(r.tip.position, r.target.position);
                r.worst = Mathf.Max(r.worst, d);
                r.sum += d;
                r.samples++;
                if (r.length == null)
                {
                    r.length = new float[r.bones.Length - 1];
                    for (int i = 0; i < r.length.Length; i++)
                        r.length[i] = Vector3.Distance(r.bones[i].position, r.bones[i + 1].position);
                }
                for (int i = 0; i < r.length.Length; i++)
                    r.stretch = Mathf.Max(r.stretch, Mathf.Abs(Vector3.Distance(r.bones[i].position, r.bones[i + 1].position) - r.length[i]));
            }
        }

        public void Judge()
        {
            foreach (var r in rigs)
            {
                results.Add((r.graph.IsRunning, $"{r.label}: instance running"));
                results.Add((r.samples > 0 && r.worst <= r.tolerance,
                    $"{r.label}: tip within {r.tolerance:0.000} m of the target (worst {r.worst:0.0000}, mean {(r.samples > 0 ? r.sum / r.samples : -1):0.0000})"));
                results.Add((r.stretch < 0.02f, $"{r.label}: bone lengths kept (worst change {r.stretch:0.00000} m)"));
            }
        }
    }
}
