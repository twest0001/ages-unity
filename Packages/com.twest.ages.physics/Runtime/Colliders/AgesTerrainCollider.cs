// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// A Unity terrain as an AGES height field. Like Unity's terrain collider it
    /// ignores the object's rotation and scale. Static only.
    /// </summary>
    [AddComponentMenu("AGES/Physics/AGES Terrain Collider")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Terrain.png")]
    public sealed class AgesTerrainCollider : AgesCollider
    {
        public TerrainData terrain;
        [Tooltip("Optional cooked asset. Without one (or if stale) the terrain is cooked when first used.")]
        public AgesGeometryAsset cooked;
        [Tooltip("Material per terrain layer (by dominant splat weight). Empty entries use Material.")]
        public AgesPhysicsMaterial[] layerMaterials;

        void Reset()
        {
            if (TryGetComponent<Terrain>(out var t)) terrain = t.terrainData;
        }

        internal override void AppendShapes(ShapeBuilder builder)
        {
            ulong id = GeometryCache.Resolve(cooked, terrain, this);
            if (id == 0) return;
            var style = Style(builder);
            if (layerMaterials != null && layerMaterials.Length > 0)
            {
                style.FaceMaterials = new ulong[layerMaterials.Length];
                for (int i = 0; i < layerMaterials.Length; i++)
                    style.FaceMaterials[i] = layerMaterials[i] != null ? layerMaterials[i].Register() : style.Material;
            }
            builder.HeightField(id, transform.position + center, style);
        }
    }
}
