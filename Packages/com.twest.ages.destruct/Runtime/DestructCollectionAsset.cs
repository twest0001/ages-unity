// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Physics;
using UnityEngine;

namespace Ages.Destruct
{
    /// <summary>A fractured mesh: the source, the recipe and what building it produced.</summary>
    [CreateAssetMenu(menuName = "AGES/Destruction/Collection", fileName = "Collection")]
    public sealed class DestructCollectionAsset : ScriptableObject
    {
        [Serializable]
        public struct Hull
        {
            public byte[] blob; // cooked phys convex, in the node's rest frame
        }

        public Mesh sourceMesh;
        public Material material;
        public Material interiorMaterial;
        public FractureRecipe recipe = new FractureRecipe();
        public DestructCookSettings settings = new DestructCookSettings();

        [HideInInspector] public byte[] cooked;
        [HideInInspector] public Mesh renderMesh; // node index per vertex in TEXCOORD3.x
        [HideInInspector] public Hull[] hulls;    // one per node
        [HideInInspector] public int nodeCount;

        ulong _id;
        ulong[] _hullIds;

        public bool IsBuilt => cooked != null && cooked.Length > 0 && hulls != null && hulls.Length == nodeCount;

        /// <summary>Content hash of the cooked blob: equal content, equal id.</summary>
        public ulong AssetId => _id != 0 ? _id : (_id = DestructSystem.Fnv64(cooked));

        public ulong HullId(int node) => _hullIds[node];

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
        }

        /// <summary>Call after replacing the cooked data.</summary>
        public void Invalidate()
        {
            _id = 0;
            _hullIds = null;
        }

        void OnEnable() => Invalidate();
    }
}
