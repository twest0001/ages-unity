// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    public enum AgesGeometryKind
    {
        Convex = AgesPhysH.AGES_PHYS_GEOM_CONVEX,
        Mesh = AgesPhysH.AGES_PHYS_GEOM_MESH,
        HeightField = AgesPhysH.AGES_PHYS_GEOM_HEIGHTFIELD,
    }

    /// <summary>
    /// Cooked collision geometry: the library's blob for a convex hull, a triangle
    /// mesh or a terrain, with the hash of what it was cooked from. Re-cooked when the
    /// source changes. Colliders without one cook at run time instead.
    /// </summary>
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Geometry.png")]
    public sealed class AgesGeometryAsset : ScriptableObject
    {
        [Tooltip("What the asset holds: a convex hull, a triangle mesh, or a height field from terrain.")]
        public AgesGeometryKind kind = AgesGeometryKind.Convex;
        [Tooltip("The mesh a convex hull or triangle mesh was cooked from.")] public Mesh sourceMesh;
        [Tooltip("The terrain a height field was cooked from.")] public TerrainData sourceTerrain;
        [Tooltip("Rounding radius kept inside a hull, m. Negative: library default.")] public float margin = -1f;
        [Tooltip("Keep every hull vertex instead of merging nearly flat faces.")] public bool noSimplify;
        [SerializeField, HideInInspector] byte[] blob;
        [SerializeField, HideInInspector] ulong sourceHash;
        [SerializeField, HideInInspector] ulong contentHash;
        [SerializeField, HideInInspector] ulong assetKey;
        [SerializeField, HideInInspector] string cookError;
        [SerializeField, HideInInspector] long cookedTicks;

        public byte[] Blob => blob;
        public ulong ContentHash => contentHash;
        public ulong SourceHash => sourceHash;
        public string CookError => cookError;
        public System.DateTime CookedAt => cookedTicks == 0 ? default : new System.DateTime(cookedTicks);
        public bool IsCooked => blob != null && blob.Length > 0;
        public bool IsStale => !IsCooked || sourceHash != CurrentSourceHash();

        /// <summary>Geometry id registered with the library: asset identity mixed with the cooked content.</summary>
        public ulong GeometryId => PhysSystem.NonZero(PhysSystem.Fnv64(contentHash, PhysSystem.Fnv64(assetKey)));

        public ulong CurrentSourceHash()
        {
            if (kind == AgesGeometryKind.HeightField) return sourceTerrain == null ? 0 : PhysCooker.HashTerrain(sourceTerrain);
            return sourceMesh == null ? 0 : PhysCooker.HashMesh(sourceMesh, kind, margin, noSimplify);
        }

        /// <summary>Cooks from the source. Returns false (and records why) if it can't.</summary>
        public bool Cook()
        {
            try
            {
                switch (kind)
                {
                    case AgesGeometryKind.Convex:
                        blob = PhysCooker.CookConvex(sourceMesh, margin, noSimplify);
                        break;
                    case AgesGeometryKind.Mesh:
                        blob = PhysCooker.CookMesh(sourceMesh);
                        break;
                    default:
                        blob = PhysCooker.CookTerrain(sourceTerrain);
                        break;
                }
                sourceHash = CurrentSourceHash();
                contentHash = PhysCooker.HashBytes(blob);
                cookError = "";
                cookedTicks = System.DateTime.Now.Ticks;
            }
            catch (System.Exception e)
            {
                blob = null;
                sourceHash = contentHash = 0;
                cookError = e.Message;
                return false;
            }
            finally
            {
#if UNITY_EDITOR
                string guid = UnityEditor.AssetDatabase.AssetPathToGUID(UnityEditor.AssetDatabase.GetAssetPath(this));
                if (!string.IsNullOrEmpty(guid)) assetKey = PhysSystem.Fnv64(guid);
                UnityEditor.EditorUtility.SetDirty(this);
#endif
            }
            return true;
        }
    }
}
