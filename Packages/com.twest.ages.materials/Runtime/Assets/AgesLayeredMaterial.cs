// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Materials
{
    /// <summary>Matches AGES_MAT_OP_*.</summary>
    public enum LayerOperator { Blend, Horizontal, Vertical, Add }

    /// <summary>Matches AGES_MAT_BLEND_*.</summary>
    public enum SurfaceMode { Opaque, Masked, Translucent }

    [Serializable]
    public struct LayerEntry
    {
        [Tooltip("Set a layer, or a layered material to nest it.")]
        public AgesMaterialLayer layer;
        public AgesLayeredMaterial subMaterial;
        public AgesMaterialBlend blend;
        public LayerOperator op;
        public bool disabled;
    }

    /// <summary>A shader compiled for one topology of a material.</summary>
    [Serializable]
    public struct MaterialVariant
    {
        public ulong topologyHash;
        public Shader shader;
    }

    /// <summary>A stack of layers, base first.</summary>
    [CreateAssetMenu(menuName = "AGES/Materials/Layered Material", fileName = "LayeredMaterial")]
    public sealed class AgesLayeredMaterial : ScriptableObject, IMaterialDocument
    {
        [SerializeField, HideInInspector] uint id;
        public SurfaceMode surface;
        public bool twoSided;
        [Range(0, 1)] public float alphaCutoff = 0.5f;
        public List<LayerEntry> entries = new List<LayerEntry>();

        // Written by the editor compiler.
        [SerializeField, HideInInspector] List<MaterialVariant> variants = new List<MaterialVariant>();

        public uint Id => id;
        internal void SetId(uint value) => id = value;
        internal List<MaterialVariant> Variants => variants;

        public Shader FindShader(ulong topologyHash)
        {
            foreach (var v in variants)
                if (v.topologyHash == topologyHash) return v.shader;
            return null;
        }

        /// <summary>Registers this material and everything it uses.</summary>
        public bool RegisterAll() => RegisterAll(new HashSet<AgesLayeredMaterial>());

        bool RegisterAll(HashSet<AgesLayeredMaterial> visited)
        {
            if (!visited.Add(this)) return true; // the library reports cycles
            bool ok = true;
            foreach (var e in entries)
            {
                if (e.layer != null) ok &= MaterialsSystem.Register(e.layer);
                else if (e.subMaterial != null) ok &= e.subMaterial.RegisterAll(visited);
                if (e.blend != null) ok &= MaterialsSystem.Register(e.blend);
            }
            return MaterialsSystem.Register(this) && ok;
        }

        public unsafe int Send(AgesMaterialsApi* api, void* ctx)
        {
            var list = stackalloc AgesMatEntry[(int)AgesMaterialsH.AGES_MAT_MAX_ENTRIES];
            uint count = 0;
            foreach (var e in entries)
            {
                if (count == AgesMaterialsH.AGES_MAT_MAX_ENTRIES) break;
                // An empty entry keeps its place so that entry paths stay stable: a disabled
                // reference to layer id 1, which is never looked up while disabled.
                bool sub = e.layer == null && e.subMaterial != null;
                uint source = e.layer != null ? e.layer.Id : sub ? e.subMaterial.Id : 0u;
                uint flags = sub ? AgesMaterialsH.AGES_MAT_ENTRY_SUBMATERIAL : 0u;
                if (e.disabled || source == 0) flags |= AgesMaterialsH.AGES_MAT_ENTRY_DISABLED;
                list[count++] = new AgesMatEntry
                {
                    source_id = source == 0 ? 1u : source,
                    blend_id = e.blend != null ? e.blend.Id : 0u,
                    op = (int)e.op,
                    flags = flags,
                };
            }
            if (count == 0) return AgesAbiH.AGES_ERR_INVALID_ARG;
            var d = new AgesMatMaterialDesc
            {
                size = (uint)sizeof(AgesMatMaterialDesc),
                version = AgesMaterialsH.AGES_MAT_MATERIAL_DESC_VERSION,
                blend_mode = (int)surface,
                flags = twoSided ? AgesMaterialsH.AGES_MAT_MATERIAL_TWO_SIDED : 0u,
                alpha_cutoff = alphaCutoff,
                entry_count = count,
                entries = list,
            };
            return api->material_set(ctx, id, &d);
        }
    }
}
