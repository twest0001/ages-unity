// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>Triangle-mesh collision for static or kinematic bodies. Submeshes can carry their own materials.</summary>
    [AddComponentMenu("AGES/Physics/AGES Mesh Collider")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Mesh.png")]
    public sealed class AgesMeshCollider : AgesCollider
    {
        public Mesh mesh;
        [Tooltip("Optional cooked asset. Without one (or if stale) the mesh is cooked when first used.")]
        public AgesGeometryAsset cooked;
        [Tooltip("Material per submesh. Empty entries use Material.")] public AgesPhysicsMaterial[] submeshMaterials;

        void Reset()
        {
            if (TryGetComponent<MeshFilter>(out var filter)) mesh = filter.sharedMesh;
        }

        internal override void AppendShapes(ShapeBuilder builder)
        {
            ulong id = GeometryCache.Resolve(cooked, mesh, AgesGeometryKind.Mesh, -1f, this);
            if (id == 0) return;
            var style = Style(builder);
            if (submeshMaterials != null && submeshMaterials.Length > 0)
            {
                style.FaceMaterials = new ulong[submeshMaterials.Length];
                for (int i = 0; i < submeshMaterials.Length; i++)
                    style.FaceMaterials[i] = submeshMaterials[i] != null ? submeshMaterials[i].Register() : style.Material;
            }
            var t = transform;
            builder.Geometry(AgesPhysH.AGES_PHYS_GEOM_MESH, id, t.TransformPoint(center), t.rotation, t.lossyScale, style);
        }
    }
}
