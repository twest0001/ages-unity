// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Sdf
{
    /// <summary>How a mesh is baked.</summary>
    [Serializable]
    public struct SdfBakeOptions
    {
        [Tooltip("Mip 0 voxels per meter.")]
        [Min(0.1f)] public float voxelsPerMetre;
        [Tooltip("Multiplies the density for this asset.")]
        [Range(0.1f, 4f)] public float resolutionScale;
        [Tooltip("Upper limit of mip 0 voxels per axis; halved while the resolution scale is 1 or less.")]
        [Range(8, 2048)] public int maxResolution;
        [Tooltip("Treat every triangle as two sided (foliage, open shells).")]
        public bool twoSided;

        public static SdfBakeOptions Default => new SdfBakeOptions { voxelsPerMetre = 20f, resolutionScale = 1f, maxResolution = 256 };
    }

    /// <summary>A baked mesh distance field: the library's asset blob and what it was made from.</summary>
    [CreateAssetMenu(menuName = "AGES/Distance Fields/Mesh Distance Field", fileName = "MeshDistanceField")]
    [UnityEngine.Icon("Packages/com.twest.ages.sdf/Editor/Icons/AgesSdfAsset.png")]
    public sealed class SdfMeshAsset : ScriptableObject
    {
        // Offsets in ages_sdf_asset_header and ages_sdf_asset_mip (ages_sdf.h).
        const int HeaderBytes = 64, MipBytes = 64, FlagsAt = 20, BoundsMinAt = 32, BoundsMaxAt = 48;

        [Tooltip("Mesh the distance field is baked from.")]
        [SerializeField] Mesh sourceMesh;
        [Tooltip("Settings used when the distance field is baked, such as resolution.")]
        [SerializeField] SdfBakeOptions options = SdfBakeOptions.Default;
        [SerializeField, HideInInspector] byte[] blob;
        [SerializeField, HideInInspector] Hash128 contentHash;

        [NonSerialized] int _revision;

        public Mesh SourceMesh { get => sourceMesh; set => sourceMesh = value; }
        public SdfBakeOptions Options { get => options; set => options = value; }
        public bool HasData => blob != null && blob.Length >= HeaderBytes + AgesSdfH.AGES_SDF_NUM_MIPS * MipBytes;
        /// <summary>The library's blob. Do not modify.</summary>
        public byte[] Blob => blob;
        /// <summary>Hash of the mesh and options the blob was baked from.</summary>
        public Hash128 ContentHash => contentHash;
        /// <summary>Changes whenever the blob does, so users can register it again.</summary>
        public int Revision => _revision;

        public void SetBake(byte[] data, Hash128 hash)
        {
            blob = data;
            contentHash = hash;
            ++_revision;
        }

        /// <summary>Padded mesh-local bounds of the field.</summary>
        public Bounds Bounds
        {
            get
            {
                if (!HasData) return default;
                var min = ReadVector(BoundsMinAt);
                var max = ReadVector(BoundsMaxAt);
                var b = new Bounds();
                b.SetMinMax(min, max);
                return b;
            }
        }

        public bool MostlyTwoSided => HasData && (BitConverter.ToUInt32(blob, FlagsAt) & AgesSdfH.AGES_SDF_ASSET_MOSTLY_TWO_SIDED) != 0;

        /// <summary>Bricks per axis of a mip.</summary>
        public Vector3Int MipDimensions(int mip)
        {
            if (!HasData || mip < 0 || mip >= AgesSdfH.AGES_SDF_NUM_MIPS) return default;
            int at = HeaderBytes + mip * MipBytes;
            return new Vector3Int(BitConverter.ToInt32(blob, at), BitConverter.ToInt32(blob, at + 4), BitConverter.ToInt32(blob, at + 8));
        }

        /// <summary>Bytes of stored bricks of a mip.</summary>
        public long MipBrickBytes(int mip)
        {
            if (!HasData || mip < 0 || mip >= AgesSdfH.AGES_SDF_NUM_MIPS) return 0;
            return BitConverter.ToUInt32(blob, HeaderBytes + mip * MipBytes + 12) * (long)AgesSdfH.AGES_SDF_BRICK_BYTES;
        }

        Vector3 ReadVector(int at) =>
            new Vector3(BitConverter.ToSingle(blob, at), BitConverter.ToSingle(blob, at + 4), BitConverter.ToSingle(blob, at + 8));

        void OnValidate()
        {
            if (options.voxelsPerMetre <= 0f) options = SdfBakeOptions.Default;
        }
    }
}
