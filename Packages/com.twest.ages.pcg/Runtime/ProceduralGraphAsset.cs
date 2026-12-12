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
            [Tooltip("Stable id the runtime registers this mesh under.")]
            public ulong assetId;
            [Tooltip("Mesh that the graph can spawn.")]
            public Mesh mesh;
            [Tooltip("One material per submesh; the last one is used for any further submeshes.")]
            public Material[] materials;
            [Tooltip("Bounds of the mesh in its local space, in meters.")]
            public Bounds localBounds;
            [Tooltip("Whether spawned instances cast shadows: on, off, two sided, or shadows only.")]
            public UnityEngine.Rendering.ShadowCastingMode shadows = UnityEngine.Rendering.ShadowCastingMode.On;
            [Tooltip("Whether spawned instances receive shadows.")]
            public bool receiveShadows = true;
            [Tooltip("Shader property names for the spawner's custom floats (default _AgesCustom0, _AgesCustom1, ...).")]
            public string[] customProperties;
        }

        [Serializable]
        public sealed class PrefabEntry
        {
            [Tooltip("Stable id the runtime registers this prefab under.")]
            public ulong assetId;
            [Tooltip("Prefab that the graph can spawn.")]
            public GameObject prefab;
        }

        [Serializable]
        public struct NodeMapEntry
        {
            [Tooltip("Unique id of the graph node.")]
            public Hash128 id;
            [Tooltip("Index of the node in the compiled graph.")]
            public int nodeIndex;
        }

        [Serializable]
        public sealed class ParameterInfo
        {
            [Tooltip("Name of the graph parameter.")]
            public string name;
            [Tooltip("AGES_PCG_ATTR_*")]
            public int type;
            [Tooltip("Default value for number, vector, and bool parameters.")]
            public Vector4 number;
            [Tooltip("Default value for text parameters.")]
            public string text;
        }

        [HideInInspector] public byte[] blob;
        [Tooltip("Stable id the runtime registers the graph under.")]
        public ulong assetId;
        [Tooltip("Meshes the graph can spawn.")]
        public MeshEntry[] meshes = Array.Empty<MeshEntry>();
        [Tooltip("Prefabs the graph can spawn.")]
        public PrefabEntry[] prefabs = Array.Empty<PrefabEntry>();
        [Tooltip("Maps graph node ids to their index in the compiled graph.")]
        public NodeMapEntry[] nodes = Array.Empty<NodeMapEntry>();
        [Tooltip("Parameters the graph exposes for overrides.")]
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
