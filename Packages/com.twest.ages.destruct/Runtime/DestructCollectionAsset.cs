// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Physics;
using UnityEngine;

namespace Ages.Destruct
{
    /// <summary>A fractured mesh: the source, the recipe and what building it produced.</summary>
    [CreateAssetMenu(menuName = "AGES/Destruction/Collection", fileName = "Collection")]
    [UnityEngine.Icon("Packages/com.twest.ages.destruct/Editor/Icons/AgesDestructAsset.png")]
    public sealed class DestructCollectionAsset : ScriptableObject
    {
        [Serializable]
        public struct Hull
        {
            [Tooltip("cooked phys convex, in the node's rest frame")]
            public byte[] blob; // cooked phys convex, in the node's rest frame
        }

        /// <summary>One convex part of a concave leaf: its pieces collide with these instead of the node's hull.</summary>
        [Serializable]
        public struct PartHull
        {
            public int node;
            public int part;
            [Tooltip("cooked phys convex, in the node's rest frame")]
            public byte[] blob;
        }

        [Tooltip("Mesh that is fractured into pieces.")]
        public Mesh sourceMesh;
        [Tooltip("Material for the outer surface of the pieces (every submesh without an entry in Materials).")]
        public Material material;
        [Tooltip("One material per submesh of the source mesh. Empty: Material for all of them.")]
        public Material[] materials = Array.Empty<Material>();
        [Tooltip("Material for the newly cut inside faces of the pieces.")]
        public Material interiorMaterial;
        [Tooltip("More meshes fractured with the source as one collection (a compound): each closed solid becomes a part.")]
        public System.Collections.Generic.List<DestructSourcePart> parts = new System.Collections.Generic.List<DestructSourcePart>();
        [Tooltip("Ordered fracture steps that turn the source mesh into pieces.")]
        public FractureRecipe recipe = new FractureRecipe();
        [Tooltip("Overrides of the default cook settings for density, break thresholds and debris removal.")]
        public DestructCookSettings settings = new DestructCookSettings();

        [HideInInspector] public byte[] cooked;
        [HideInInspector] public Mesh renderMesh; // node index per vertex in TEXCOORD3.x
        [HideInInspector] public Hull[] hulls;    // one per node
        [HideInInspector] public PartHull[] partHulls = Array.Empty<PartHull>(); // convex parts of concave leaves
        [HideInInspector] public int nodeCount;
        [HideInInspector] public int[] submeshMaterials; // material id of each render submesh; null: built before ids were kept
        [HideInInspector] public int interiorMaterialId = 1;

        ulong _id;
        ulong[] _hullIds;
        System.Collections.Generic.Dictionary<long, ulong> _partIds;

        public bool IsBuilt => cooked != null && cooked.Length > 0 && hulls != null && hulls.Length == nodeCount;

        /// <summary>Content hash of the cooked blob: equal content, equal id.</summary>
        public ulong AssetId => _id != 0 ? _id : (_id = DestructSystem.Fnv64(cooked));

        public ulong HullId(int node) => _hullIds[node];

        /// <summary>Geometry of convex part `part` of a concave leaf; its whole hull if it has no such part.</summary>
        public ulong HullId(int node, int part) =>
            _partIds != null && _partIds.TryGetValue(((long)node << 8) | (uint)part, out ulong id) ? id : _hullIds[node];

        /// <summary>Material ids in build order: the source's submeshes, then each part's.</summary>
        public Material MaterialForId(int id)
        {
            if (id == interiorMaterialId) return interiorMaterial != null ? interiorMaterial : material;
            if (materials != null && id < materials.Length && materials[id] != null) return materials[id];
            int sourceCount = sourceMesh != null ? sourceMesh.subMeshCount : 1;
            int at = sourceCount;
            if (parts != null)
                foreach (var part in parts)
                {
                    int count = part.mesh != null ? part.mesh.subMeshCount : 0;
                    if (id >= at && id < at + count)
                    {
                        int k = id - at;
                        return part.materials != null && k < part.materials.Length && part.materials[k] != null ? part.materials[k] : material;
                    }
                    at += count;
                }
            return material;
        }

        /// <summary>The material of render submesh `submesh`.</summary>
        public Material MaterialForSubmesh(int submesh)
        {
            if (submeshMaterials == null || submesh >= submeshMaterials.Length)
                return submesh == 1 && interiorMaterial != null ? interiorMaterial : material; // built by an older version
            return MaterialForId(submeshMaterials[submesh]);
        }

        /// <summary>Registers the collection with the destruct library and its hulls with AGES Physics.</summary>
        public void Register()
        {
            if (!IsBuilt) throw new InvalidOperationException($"{name} has not been built: select it and press Fracture.");
            DestructSystem.EnsureAsset(AssetId, cooked);
            PhysSystem.Open();
            if (_hullIds == null)
            {
                _hullIds = new ulong[hulls.Length];
                for (int i = 0; i < hulls.Length; i++) _hullIds[i] = DestructSystem.Fnv64(hulls[i].blob);
            }
            for (int i = 0; i < hulls.Length; i++) PhysSystem.EnsureGeometry(_hullIds[i], hulls[i].blob);
            if (_partIds == null && partHulls != null && partHulls.Length > 0)
            {
                _partIds = new System.Collections.Generic.Dictionary<long, ulong>();
                foreach (var p in partHulls) _partIds[((long)p.node << 8) | (uint)p.part] = DestructSystem.Fnv64(p.blob);
            }
            if (partHulls != null)
                foreach (var p in partHulls) PhysSystem.EnsureGeometry(_partIds[((long)p.node << 8) | (uint)p.part], p.blob);
        }

        /// <summary>Call after replacing the cooked data.</summary>
        public void Invalidate()
        {
            _id = 0;
            _hullIds = null;
            _partIds = null;
        }

        void OnEnable() => Invalidate();
    }
}
