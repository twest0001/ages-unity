// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using UnityEngine;

namespace Ages.Volumetrics
{
    /// <summary>A cooked sparse volume ("AVOL" bytes). M1 keeps the whole file in the asset.</summary>
    [CreateAssetMenu(menuName = "AGES/Volumetrics/Sparse Volume Asset", fileName = "SparseVolume")]
    [UnityEngine.Icon("Packages/com.twest.ages.volume/Editor/Icons/AgesVolumeAsset.png")]
    public sealed class AgesSparseVolumeAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] byte[] m_Cooked;
        [SerializeField, HideInInspector] long m_AssetId;

        NativeArray<byte> m_Native;

        public bool IsCooked => m_Cooked != null && m_Cooked.Length >= 256;
        public long CookedBytes => m_Cooked?.Length ?? 0;
        /// <summary>The id this asset is registered under in the library.</summary>
        public ulong AssetId => unchecked((ulong)m_AssetId);

        public Vector3Int Voxels => IsCooked
            ? new Vector3Int((int)ReadUInt(40), (int)ReadUInt(44), (int)ReadUInt(48))
            : Vector3Int.zero;
        public int FrameCount => IsCooked ? (int)ReadUInt(56) : 0;
        public float VoxelSizeMeters => IsCooked ? BitConverter.ToSingle(m_Cooked, 64) : 0f;
        public Vector3 OriginMeters => IsCooked
            ? new Vector3(BitConverter.ToSingle(m_Cooked, 68), BitConverter.ToSingle(m_Cooked, 72),
                BitConverter.ToSingle(m_Cooked, 76))
            : Vector3.zero;
        /// <summary>Asset-local box in metres.</summary>
        public Bounds LocalBounds
        {
            get
            {
                var size = (Vector3)Voxels * VoxelSizeMeters;
                return new Bounds(OriginMeters + size * 0.5f, size);
            }
        }

        // Offsets are those of ages_volume_file_header.
        uint ReadUInt(int offset) => BitConverter.ToUInt32(m_Cooked, offset);

        public void SetCooked(byte[] cooked)
        {
            DisposeNative();
            m_Cooked = cooked;
            if (m_AssetId == 0) m_AssetId = BitConverter.ToInt64(Guid.NewGuid().ToByteArray(), 0) | 1L;
        }

        /// <summary>The cooked file in native memory, which streaming reads tiles from.</summary>
        public NativeArray<byte> Native
        {
            get
            {
                if (!m_Native.IsCreated && IsCooked) m_Native = new NativeArray<byte>(m_Cooked, Allocator.Persistent);
                return m_Native;
            }
        }

        void DisposeNative()
        {
            if (m_Native.IsCreated) m_Native.Dispose();
        }

        void OnDisable() => DisposeNative();
    }
}
