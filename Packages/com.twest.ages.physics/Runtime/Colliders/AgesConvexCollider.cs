// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>The convex hull of a mesh. Works on dynamic bodies.</summary>
    [AddComponentMenu("AGES/Physics/AGES Convex Collider")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Convex.png")]
    public sealed class AgesConvexCollider : AgesCollider
    {
        public Mesh mesh;
        [Tooltip("Optional cooked asset. Without one (or if stale) the hull is cooked when first used.")]
        public AgesGeometryAsset cooked;
        [Tooltip("Rounding radius kept inside the hull, m. Negative: library default.")] public float margin = -1f;

        void Reset()
        {
            if (TryGetComponent<MeshFilter>(out var filter)) mesh = filter.sharedMesh;
        }

        internal override void AppendShapes(ShapeBuilder builder)
        {
            ulong id = GeometryCache.Resolve(cooked, mesh, AgesGeometryKind.Convex, margin, this);
            if (id == 0) return;
            var t = transform;
            var scale = t.lossyScale;
            builder.Geometry(AgesPhysH.AGES_PHYS_GEOM_CONVEX, id, t.TransformPoint(center), t.rotation, scale, Style(builder));
        }
    }
}
