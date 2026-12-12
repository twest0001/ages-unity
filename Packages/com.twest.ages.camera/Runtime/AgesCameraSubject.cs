// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Cameras
{
    /// <summary>What a camera follows: one "context" of a brain, with its pivot, tags, targets and camera set.</summary>
    [AddComponentMenu("AGES/Camera/Camera Subject")]
    [UnityEngine.Icon("Packages/com.twest.ages.camera/Editor/Icons/AgesCameraComponent.png")]
    public sealed class AgesCameraSubject : MonoBehaviour
    {
        [Serializable]
        public struct Target
        {
            [Tooltip("Transform that framing nodes keep in view.")]
            public Transform transform;
            [Tooltip("metres")] public float radius;
            [Tooltip("Relative importance of this target when several are framed; higher pulls the framing closer.")]
            public float weight;
        }

        [Tooltip("Camera brain this subject feeds.")]
        public AgesCameraBrain brain;
        [Tooltip("Camera set that defines the rigs and rules for this subject.")]
        public AgesCameraSet set;
        [Tooltip("The highest priority enabled subject of a brain wins")] public int priority;
        [Tooltip("meters, local to this transform")] public Vector3 pivotOffset = new Vector3(0f, 1.5f, 0f);
        [Tooltip("At most 4")] public List<string> tags = new List<string>();
        [Tooltip("Framing targets, at most 8; none = the pivot")] public List<Target> targets = new List<Target>();

        internal AgesCameraContext Context;
        internal bool CutPending = true;
        Vector3 _last;
        bool _hasLast;

        void OnEnable() { CutPending = true; _hasLast = false; AgesCameraWorld.Add(this); }
        void OnDisable() => AgesCameraWorld.Remove(this);

        /// <summary>Call after moving the subject somewhere else in one step.</summary>
        public void Teleport() => CutPending = true;

        public void SetFloat(string name, float v) { if (brain) AgesCameraWorld.Write(brain, this, name, AgesCameraH.AGES_CAMERA_VAR_FLOAT, new Vector4(v, 0)); }
        public void SetBool(string name, bool v) { if (brain) AgesCameraWorld.Write(brain, this, name, AgesCameraH.AGES_CAMERA_VAR_BOOL, new Vector4(v ? 1 : 0, 0)); }

        public Vector3 PivotPosition => transform.TransformPoint(pivotOffset);

        void OnDrawGizmosSelected()
        {
            Gizmos.color = Color.cyan;
            Gizmos.DrawWireSphere(PivotPosition, 0.1f);
            Gizmos.color = Color.green;
            foreach (var t in targets)
                if (t.transform) Gizmos.DrawWireSphere(t.transform.position, t.radius);
        }

        internal AgesCameraContextInput BuildInput(float dt)
        {
            var p = PivotPosition;
            var q = transform.rotation;
            var v = _hasLast && !CutPending && dt > 1e-5f ? (p - _last) / dt : Vector3.zero;
            _last = p;
            _hasLast = true;
            var input = new AgesCameraContextInput
            {
                context = Context,
                pivot = new AgesTransform
                {
                    rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                    pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                    scale = new AgesVec3 { x = 1f, y = 1f, z = 1f },
                },
                velocity = new AgesVec3 { x = v.x, y = v.y, z = v.z },
                tag_count = (uint)Math.Min(tags.Count, 4),
                priority = priority,
                flags = CutPending ? AgesCameraH.AGES_CAMERA_CONTEXT_CUT : 0u,
            };
            unsafe { for (int i = 0; i < input.tag_count; i++) input.tags[i] = AgesCore.NameId(tags[i]); }
            CutPending = false;
            return input;
        }
    }
}
