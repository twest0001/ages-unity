// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Terrain
{
    /// <summary>
    /// Base data of a terrain: layout, 16-bit heights, one weight plane per layer
    /// and a hole mask. Runtime edits live in the instance, not here.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Terrain/Terrain Asset", fileName = "Terrain")]
    [UnityEngine.Icon("Packages/com.twest.ages.terrain/Editor/Icons/AgesTerrainAsset.png")]
    public sealed class AgesTerrainAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] long m_Id;

        [Tooltip("Number of terrain components along X.")]
        [Min(1)] public int componentsX = 4;
        [Tooltip("Number of terrain components along Y.")]
        [Min(1)] public int componentsY = 4;
        [Tooltip("Subsections per component side, 1 or 2; each subsection is drawn and culled on its own.")]
        [Range(1, 2)] public int subsections = 1;
        [Tooltip("Power of two, 8..256")] public int subsectionVerts = 64;
        [Tooltip("Meters between samples")] public float spacing = 1f;
        [Tooltip("Meters per 16-bit step")] public float heightStep = 1f / 128f;
        [Tooltip("Paintable surface layers of the terrain.")]
        public AgesTerrainLayer[] layers = Array.Empty<AgesTerrainLayer>();

        [SerializeField, HideInInspector] byte[] m_Heights;    // 16-bit little-endian
        [SerializeField, HideInInspector] byte[] m_Weights;    // layer planes
        [SerializeField, HideInInspector] byte[] m_Visibility; // empty = solid

        [NonSerialized] ushort[] _heights;

        public ulong Id
        {
            get
            {
                if (m_Id == 0) m_Id = BitConverter.ToInt64(Guid.NewGuid().ToByteArray(), 0) | 1L;
                return (ulong)m_Id;
            }
        }

        public int QuadsPerComponent => subsections * (subsectionVerts - 1);
        public int GridX => componentsX * QuadsPerComponent + 1;
        public int GridY => componentsY * QuadsPerComponent + 1;
        public int LayerCount => layers?.Length ?? 0;

        public bool IsValidLayout =>
            componentsX >= 1 && componentsY >= 1 && subsections >= 1 && subsections <= 2
            && subsectionVerts >= 8 && subsectionVerts <= 256 && (subsectionVerts & (subsectionVerts - 1)) == 0
            && (long)componentsX * subsections * subsectionVerts <= AgesTerrainH.AGES_TERRAIN_MAX_ATLAS_SIDE
            && (long)componentsY * subsections * subsectionVerts <= AgesTerrainH.AGES_TERRAIN_MAX_ATLAS_SIDE
            && spacing > 0f && heightStep > 0f && LayerCount <= AgesTerrainH.AGES_TERRAIN_MAX_LAYERS;

        internal AgesTerrainLayout NativeLayout => new AgesTerrainLayout
        {
            components_x = (uint)componentsX,
            components_y = (uint)componentsY,
            subsections = (uint)subsections,
            subsection_verts = (uint)subsectionVerts,
            spacing_right = spacing,
            spacing_forward = spacing,
            height_step = heightStep,
        };

        internal ushort[] Heights
        {
            get
            {
                int samples = GridX * GridY;
                if (_heights != null && _heights.Length == samples) return _heights;
                _heights = new ushort[samples];
                if (m_Heights != null && m_Heights.Length == samples * 2)
                    Buffer.BlockCopy(m_Heights, 0, _heights, 0, m_Heights.Length);
                else
                    for (int i = 0; i < samples; i++) _heights[i] = (ushort)AgesTerrainH.AGES_TERRAIN_HEIGHT_MID;
                return _heights;
            }
        }

        // A plane set of the wrong size (the layout or layers changed) is ignored.
        internal byte[] Weights =>
            m_Weights != null && m_Weights.Length == GridX * GridY * LayerCount ? m_Weights : Array.Empty<byte>();

        internal byte[] Visibility =>
            m_Visibility != null && m_Visibility.Length == GridX * GridY ? m_Visibility : Array.Empty<byte>();

        /// <summary>Replaces the data. Heights are GridX*GridY; weights are one plane per layer or null.</summary>
        public void SetData(ushort[] heights, byte[] weights = null, byte[] visibility = null)
        {
            int samples = GridX * GridY;
            if (heights == null || heights.Length != samples) throw new ArgumentException($"need {samples} heights");
            if (weights != null && weights.Length != samples * LayerCount) throw new ArgumentException("weights: one plane per layer");
            if (visibility != null && visibility.Length != samples) throw new ArgumentException($"need {samples} visibility values");
            m_Heights = new byte[samples * 2];
            Buffer.BlockCopy(heights, 0, m_Heights, 0, m_Heights.Length);
            m_Weights = weights != null ? (byte[])weights.Clone() : null;
            m_Visibility = visibility != null ? (byte[])visibility.Clone() : null;
            _heights = null;
        }

        void OnValidate() => _heights = null;
    }
}
