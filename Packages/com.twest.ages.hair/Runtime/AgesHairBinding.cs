// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Hair
{
    /// <summary>Attaches the roots of a groom to a mesh. Rebuild it when either changes.</summary>
    [CreateAssetMenu(menuName = "AGES/Hair/Binding", fileName = "HairBinding")]
    [UnityEngine.Icon("Packages/com.twest.ages.hair/Editor/Icons/AgesHairAsset.png")]
    public sealed class AgesHairBinding : ScriptableObject
    {
        [Tooltip("Groom whose strand roots are attached to the mesh.")]
        public AgesHairGroom groom;
        [Tooltip("Mesh surface the roots are attached to; it needs Read/Write enabled.")]
        public Mesh mesh;
        [Tooltip("A root farther than this from the surface fails the cook. 0: no limit.")]
        [Min(0f)] public float maxDistance;

        [SerializeField, HideInInspector] byte[] cooked;

        public byte[] Cooked => cooked;

        public unsafe void Cook()
        {
            if (groom == null || mesh == null) throw new InvalidOperationException("Assign a groom and a mesh.");
            if (!mesh.isReadable) throw new InvalidOperationException($"Enable Read/Write on mesh '{mesh.name}'.");
            if (groom.Cooked == null || groom.Cooked.Length == 0) groom.Cook();
            if (!HairSystem.TryOpen()) throw new InvalidOperationException(HairSystem.Error);
            var handle = HairSystem.Handle;
            handle.Complete();
            void* ctx = handle.Context;
            var api = handle.Api;

            var vertices = mesh.vertices;
            var triangles = mesh.triangles;
            var indices = new uint[triangles.Length];
            for (int i = 0; i < triangles.Length; i++) indices[i] = (uint)triangles[i];

            // A private id: the groom is registered only for the duration of the cook.
            ulong id = ulong.MaxValue;
            fixed (byte* blob = groom.Cooked)
                AgesCore.Check(api.asset_register(ctx, id, blob, (ulong)groom.Cooked.Length), "asset_register");
            try
            {
                fixed (Vector3* p = vertices)
                fixed (uint* ix = indices)
                {
                    var desc = new AgesHairMeshDesc
                    {
                        size = (uint)sizeof(AgesHairMeshDesc),
                        version = AgesHairH.AGES_HAIR_COOK_VERSION,
                        vertex_count = (uint)vertices.Length,
                        index_count = (uint)indices.Length,
                        positions = (AgesVec3*)p,
                        indices = ix,
                    };
                    var settings = new AgesHairBindingSettings
                    {
                        size = (uint)sizeof(AgesHairBindingSettings),
                        version = AgesHairH.AGES_HAIR_COOK_VERSION,
                        max_distance_m = maxDistance,
                    };
                    var d = desc;
                    var s = settings;
                    var pd = &d;
                    var ps = &s;
                    cooked = HairSystem.CollectBlob(w => api.binding_cook(ctx, id, pd, ps, w), "binding_cook");
                }
            }
            finally { api.asset_unregister(ctx, id); }
        }
    }
}
