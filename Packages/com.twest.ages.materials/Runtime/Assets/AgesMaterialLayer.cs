// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Materials
{
    /// <summary>Slab attributes; the values match AGES_MAT_ATTR_*.</summary>
    public enum LayerAttribute
    {
        BaseColor = 0, F0, F90, Roughness, Anisotropy, Roughness2, Roughness2Weight, Normal, NormalStrength,
        Coverage, Emissive, Occlusion, MeanFreePath, Thickness, FuzzAmount, FuzzColor, FuzzRoughness,
        FilmThickness, FilmIor, Metallic, Specular,
    }

    [Flags]
    public enum LayerFeatures
    {
        Metallic = 1, Anisotropy = 2, SecondLobe = 4, Fuzz = 8, ThinFilm = 16, Subsurface = 32, Unlit = 64,
    }

    public enum TextureChannels { Rgba, R, G, B, A }

    [Serializable]
    public struct LayerValue
    {
        [Tooltip("Material attribute this value sets.")]
        public LayerAttribute attribute;
        [Tooltip("Colors in linear space; scalar attributes use X.")]
        public Vector4 value;
    }

    [Serializable]
    public struct LayerTexture
    {
        [Tooltip("Material attribute this texture drives.")]
        public LayerAttribute attribute;
        [Tooltip("Texture that supplies the attribute.")]
        public Texture2D texture;
        [Tooltip("Which channels of the texture are read.")]
        public TextureChannels channels;
        [Tooltip("UV set the texture uses, 0 or 1.")]
        [Range(0, 1)] public int uvSet;
    }

    /// <summary>One slab: a single BSDF's attributes and textures.</summary>
    [CreateAssetMenu(menuName = "AGES/Materials/Layer", fileName = "Layer")]
    [UnityEngine.Icon("Packages/com.twest.ages.materials/Editor/Icons/AgesMaterialsAsset.png")]
    public sealed class AgesMaterialLayer : ScriptableObject, IMaterialDocument
    {
        [SerializeField, HideInInspector] uint id;
        [Tooltip("Optional surface features of the layer, such as anisotropy, fuzz, thin film or subsurface.")]
        public LayerFeatures features = LayerFeatures.Metallic;
        [Tooltip("Constant attribute values of the layer.")]
        public List<LayerValue> values = new List<LayerValue>();
        [Tooltip("Textures that drive attributes of the layer.")]
        public List<LayerTexture> textures = new List<LayerTexture>();
        [Tooltip("Tiling of the layer's textures along U and V.")]
        public Vector2 uvScale = Vector2.one;
        [Tooltip("Offset of the layer's textures along U and V.")]
        public Vector2 uvOffset;

        public uint Id => id;
        internal void SetId(uint value) => id = value;

        public unsafe int Send(AgesMaterialsApi* api, void* ctx)
        {
            var attrs = stackalloc AgesMatAttrValue[AgesMaterialsH.AGES_MAT_ATTR_COUNT];
            var bound = stackalloc AgesMatTextureBinding[AgesMaterialsH.AGES_MAT_ATTR_COUNT];
            uint attrCount = 0, textureCount = 0, seenValues = 0, seenTextures = 0;
            foreach (var v in values)
            {
                uint bit = 1u << (int)v.attribute;
                if ((seenValues & bit) != 0) continue; // the first entry wins
                seenValues |= bit;
                attrs[attrCount++] = new AgesMatAttrValue
                {
                    attr = (uint)v.attribute,
                    value = new AgesMatF4 { x = v.value.x, y = v.value.y, z = v.value.z, w = v.value.w },
                };
            }
            foreach (var t in textures)
            {
                uint bit = 1u << (int)t.attribute;
                if (t.texture == null || (seenTextures & bit) != 0) continue;
                seenTextures |= bit;
                uint flags = t.texture.isDataSRGB ? AgesMaterialsH.AGES_MAT_TEX_SRGB : 0u;
                if (t.attribute == LayerAttribute.Normal) flags |= AgesMaterialsH.AGES_MAT_TEX_NORMAL;
                bound[textureCount++] = new AgesMatTextureBinding
                {
                    attr = (uint)t.attribute,
                    texture_id = MaterialTextures.Add(t.texture),
                    channels = (uint)t.channels,
                    uv_set = (uint)t.uvSet,
                    flags = flags,
                };
            }
            var d = new AgesMatLayerDesc
            {
                size = (uint)sizeof(AgesMatLayerDesc),
                version = AgesMaterialsH.AGES_MAT_LAYER_DESC_VERSION,
                flags = (uint)features,
                attr_count = attrCount,
                texture_count = textureCount,
                attrs = attrs,
                textures = bound,
            };
            d.uv_scale[0] = uvScale.x;
            d.uv_scale[1] = uvScale.y;
            d.uv_offset[0] = uvOffset.x;
            d.uv_offset[1] = uvOffset.y;
            return api->layer_set(ctx, id, &d);
        }
    }
}
