// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>
    /// A cooked procedural graph with everything the runtime needs: the blob and
    /// the Unity objects its spawner entries name. The graph importer produces it;
    /// code can create one with <see cref="Create"/>.
    /// </summary>
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/ProceduralGraph.png")]
    public sealed class ProceduralGraphAsset : ScriptableObject
    {
        [Serializable]
        public sealed class MeshEntry
        {
            public ulong assetId;
            public Mesh mesh;
            [Tooltip("One material per submesh; the last one is used for any further submeshes.")]
            public Material[] materials;
            public Bounds localBounds;
            public UnityEngine.Rendering.ShadowCastingMode shadows = UnityEngine.Rendering.ShadowCastingMode.On;
            public bool receiveShadows = true;
            [Tooltip("Shader property names for the spawner's custom floats (default _AgesCustom0, _AgesCustom1, ...).")]
            public string[] customProperties;
        }

        [Serializable]
        public sealed class PrefabEntry
        {
            public ulong assetId;
            public GameObject prefab;
        }

        [Serializable]
        public struct NodeMapEntry
        {
            public Hash128 id;
            public int nodeIndex;
        }

        [Serializable]
        public sealed class ParameterInfo
        {
            public string name;
            [Tooltip("AGES_PCG_ATTR_*")]
            public int type;
            public Vector4 number;
            public string text;
        }

        [HideInInspector] public byte[] blob;
        [Tooltip("Stable id the runtime registers the graph under.")]
        public ulong assetId;
        public MeshEntry[] meshes = Array.Empty<MeshEntry>();
        public PrefabEntry[] prefabs = Array.Empty<PrefabEntry>();
        public NodeMapEntry[] nodes = Array.Empty<NodeMapEntry>();
        public ParameterInfo[] parameters = Array.Empty<ParameterInfo>();
        [Tooltip("Subgraph assets this graph uses; they are registered first.")]
        public ProceduralGraphAsset[] subgraphs = Array.Empty<ProceduralGraphAsset>();

        public static ProceduralGraphAsset Create(string name, byte[] blob, MeshEntry[] meshes = null,
                                                  PrefabEntry[] prefabs = null, ulong assetId = 0)
        {
            var asset = CreateInstance<ProceduralGraphAsset>();
            asset.name = name;
            asset.blob = blob;
            asset.meshes = meshes ?? Array.Empty<MeshEntry>();
            asset.prefabs = prefabs ?? Array.Empty<PrefabEntry>();
            asset.assetId = assetId != 0 ? assetId : (ulong)AgesCore.NameId(name) | 1ul << 40;
            return asset;
        }

        public MeshEntry FindMesh(ulong id)
        {
            foreach (var m in meshes)
                if (m != null && m.assetId == id) return m;
            foreach (var s in subgraphs)
            {
                var m = s != null ? s.FindMesh(id) : null;
                if (m != null) return m;
            }
            return null;
        }

        public PrefabEntry FindPrefab(ulong id)
        {
            foreach (var p in prefabs)
                if (p != null && p.assetId == id) return p;
            foreach (var s in subgraphs)
            {
                var p = s != null ? s.FindPrefab(id) : null;
                if (p != null) return p;
            }
            return null;
        }

        /// <summary>Registers the subgraphs, then this graph, with the library.</summary>
        public void Register() => Register(0);

        void Register(int depth)
        {
            if (depth < 8)
                foreach (var s in subgraphs)
                    if (s != null) s.Register(depth + 1);
            PcgSystem.RegisterAsset(assetId, blob);
        }
    }
}
