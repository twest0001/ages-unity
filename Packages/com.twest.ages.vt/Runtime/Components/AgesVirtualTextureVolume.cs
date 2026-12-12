// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Vt
{
    /// <summary>
    /// The box a virtual texture covers: centred on the object, sized by its scale,
    /// u along its right axis, v along its forward axis, height along its up axis.
    /// </summary>
    [ExecuteAlways]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Virtual Texturing/Virtual Texture Volume")]
    [UnityEngine.Icon("Packages/com.twest.ages.vt/Editor/Icons/AgesVtComponent.png")]
    public sealed class AgesVirtualTextureVolume : MonoBehaviour
    {
        [Tooltip("Virtual texture asset this volume shows.")]
        public AgesVirtualTexture virtualTexture;
        [Tooltip("Surfaces drawn with AGES/Virtual Texture/Lit sample the volume with the highest priority.")]
        public int samplePriority;

        Vector3 _scale;

        void OnEnable()
        {
            _scale = transform.lossyScale;
            AgesVtWorld.Register(this);
            AgesVirtualTexture.Changed += OnAssetChanged;
        }

        void OnDisable()
        {
            AgesVirtualTexture.Changed -= OnAssetChanged;
            AgesVtWorld.Unregister(this);
        }

        void OnValidate()
        {
            if (isActiveAndEnabled) AgesVtWorld.MarkDirty(this);
        }

        void Update()
        {
            if (!transform.hasChanged) return;
            transform.hasChanged = false;
            // A new size can change the page counts, which only a new texture can.
            var scale = transform.lossyScale;
            if (scale != _scale) AgesVtWorld.MarkDirty(this);
            else AgesVtWorld.VolumeMoved(this);
            _scale = scale;
        }

        void OnAssetChanged(AgesVirtualTexture changed)
        {
            if (changed == virtualTexture) AgesVtWorld.MarkDirty(this);
        }

        /// <summary>The volume in the library's terms; false when it is degenerate.</summary>
        internal unsafe bool TryGetNative(out AgesVtVolume volume)
        {
            volume = default;
            var t = transform;
            var s = t.lossyScale;
            float su = Mathf.Abs(s.x), sv = Mathf.Abs(s.z), sup = Mathf.Abs(s.y);
            if (!(su > 0f && sv > 0f && sup > 0f)) return false;
            Vector3 u = t.right, v = t.forward, up = t.up;
            var origin = t.position - 0.5f * (u * su + v * sv + up * sup);
            volume.origin[0] = origin.x;
            volume.origin[1] = origin.y;
            volume.origin[2] = origin.z;
            volume.axis_u = new AgesVec3 { x = u.x, y = u.y, z = u.z };
            volume.axis_v = new AgesVec3 { x = v.x, y = v.y, z = v.z };
            volume.axis_up = new AgesVec3 { x = up.x, y = up.y, z = up.z };
            volume.size_u = su;
            volume.size_v = sv;
            volume.size_up = sup;
            return true;
        }

        void OnDrawGizmosSelected()
        {
            var s = transform.lossyScale;
            Gizmos.matrix = Matrix4x4.TRS(transform.position, transform.rotation, s);
            Gizmos.color = new Color(0.2f, 0.8f, 1f, 1f);
            Gizmos.DrawWireCube(Vector3.zero, Vector3.one);
            Gizmos.color = new Color(0.2f, 0.8f, 1f, 0.3f);
            // The texture's u = 0, v = 0 corner.
            Gizmos.DrawLine(new Vector3(-0.5f, -0.5f, -0.5f), new Vector3(-0.35f, -0.5f, -0.5f));
            Gizmos.DrawLine(new Vector3(-0.5f, -0.5f, -0.5f), new Vector3(-0.5f, -0.5f, -0.35f));
        }
    }
}
