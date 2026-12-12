// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>
    /// A box of wind velocities (m/s, world axes) from a fluid solver or a script.
    /// Fill <see cref="Velocities"/> and call <see cref="MarkDirty"/>. The box is
    /// centred on the transform with its lossy scale as size.
    /// </summary>
    [ExecuteAlways, AddComponentMenu("AGES/Wind/Wind Velocity Volume")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep it current
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    public class WindVelocityVolume : MonoBehaviour
    {
        internal static readonly List<WindVelocityVolume> Active = new List<WindVelocityVolume>();

        [Tooltip("Cells along each axis (1-64).")]
        public Vector3Int dimensions = new Vector3Int(16, 8, 16);
        [Tooltip("Multiplier applied to all velocities in the volume; 1 keeps them as written.")]
        public float velocityScale = 1f;
        [Tooltip("Fills the volume with this velocity until a script writes its own.")]
        public Vector3 uniformVelocity = new Vector3(0f, 0f, 5f);

        NativeArray<AgesVec3> m_Velocities;
        internal bool dirty = true;
        internal Matrix4x4 sentTransform;

        /// <summary>x + dimX * (y + dimY * z).</summary>
        public NativeArray<AgesVec3> Velocities
        {
            get
            {
                int count = Clamped.x * Clamped.y * Clamped.z;
                if (!m_Velocities.IsCreated || m_Velocities.Length != count)
                {
                    if (m_Velocities.IsCreated) m_Velocities.Dispose();
                    m_Velocities = new NativeArray<AgesVec3>(count, Allocator.Persistent);
                    var v = WindMath.ToNative(uniformVelocity);
                    for (int i = 0; i < count; i++) m_Velocities[i] = v;
                    dirty = true;
                }
                return m_Velocities;
            }
        }

        internal Vector3Int Clamped => new Vector3Int(
            Mathf.Clamp(dimensions.x, 1, (int)AgesWindH.AGES_WIND_MAX_VOLUME_DIM),
            Mathf.Clamp(dimensions.y, 1, (int)AgesWindH.AGES_WIND_MAX_VOLUME_DIM),
            Mathf.Clamp(dimensions.z, 1, (int)AgesWindH.AGES_WIND_MAX_VOLUME_DIM));

        public void MarkDirty() => dirty = true;

        void OnEnable() { dirty = true; Active.Add(this); }

        void OnDisable()
        {
            Active.Remove(this);
            if (m_Velocities.IsCreated) m_Velocities.Dispose();
        }

        void OnValidate() => dirty = true;

        internal unsafe AgesWindVolumeDesc ToNative()
        {
            var size = transform.lossyScale;
            var corner = transform.position - transform.rotation * (size * 0.5f);
            var dim = Clamped;
            return new AgesWindVolumeDesc
            {
                size = (uint)sizeof(AgesWindVolumeDesc),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                uvw_to_world = WindMath.ToNative(corner, transform.rotation, size),
                dim_x = (uint)dim.x,
                dim_y = (uint)dim.y,
                dim_z = (uint)dim.z,
                velocity_to_mps = velocityScale,
                enabled = 1u,
            };
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = Color.blue;
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.DrawWireCube(Vector3.zero, Vector3.one);
        }
    }
}
