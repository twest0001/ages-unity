// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Materials
{
    /// <summary>Matches AGES_MAT_MASK_*.</summary>
    public enum MaskSource { Constant, Texture, VertexColor, Height, Slope }

    public enum MaskChannel { R = 1, G, B, A }

    /// <summary>The mask of one step of a layer stack.</summary>
    [CreateAssetMenu(menuName = "AGES/Materials/Blend", fileName = "Blend")]
    public sealed class AgesMaterialBlend : ScriptableObject, IMaterialDocument
    {
        [SerializeField, HideInInspector] uint id;
        public MaskSource source;
        public MaskChannel channel = MaskChannel.R;
        public Texture2D texture;
        [Range(0, 1)] public int uvSet;
        [Range(0, 1)] public float weight = 1;
        [Min(0)] public float contrast;
        [Range(-1, 1)] public float bias;
        [Tooltip("Slope mask: dot(normal, up) mapped from this range to 0..1.")]
        public Vector2 slopeRange = new Vector2(0, 1);
        [Tooltip("Attributes a Blend step mixes. Empty means all.")]
        public List<LayerAttribute> attributes = new List<LayerAttribute>();

        public uint Id => id;
        internal void SetId(uint value) => id = value;

        public unsafe int Send(AgesMaterialsApi* api, void* ctx)
        {
            ulong mask = 0;
            foreach (var a in attributes) mask |= 1ul << (int)a;
            bool textured = source == MaskSource.Texture || source == MaskSource.Height;
            var d = new AgesMatBlendDesc
            {
                size = (uint)sizeof(AgesMatBlendDesc),
                version = AgesMaterialsH.AGES_MAT_BLEND_DESC_VERSION,
                mask_source = (int)source,
                channel = (uint)channel,
                texture_id = textured ? MaterialTextures.Add(texture) : 0u,
                uv_set = (uint)uvSet,
                weight = weight,
                contrast = contrast,
                bias = bias,
                slope_min = slopeRange.x,
                slope_max = slopeRange.y,
                attr_mask = mask,
            };
            return api->blend_set(ctx, id, &d);
        }
    }
}
