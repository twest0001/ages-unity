// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// Finds the geometry id for a collider: a cooked asset when it is current, else a
    /// cook of the source at run time, shared between colliders until the last world
    /// goes away.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class GeometryCache
    {
        struct Key : IEquatable<Key>
        {
            public UnityEngine.Object Source;
            public AgesGeometryKind Kind;
            public float Margin;
            public bool Equals(Key o) => ReferenceEquals(Source, o.Source) && Kind == o.Kind && Margin == o.Margin;
            public override int GetHashCode() => (Source.GetHashCode() * 397) ^ (int)Kind ^ Margin.GetHashCode();
        }

        static readonly Dictionary<Key, ulong> s_Cooked = new Dictionary<Key, ulong>();
        // Assets already checked against their source in this session.
        static readonly Dictionary<AgesGeometryAsset, ulong> s_Assets = new Dictionary<AgesGeometryAsset, ulong>();

        public static void Clear()
        {
            s_Cooked.Clear();
            s_Assets.Clear();
        }

        /// <summary>Forget a source that changed, so the next use cooks it again.</summary>
        public static void Invalidate(UnityEngine.Object source)
        {
            var stale = new List<Key>();
            foreach (var k in s_Cooked.Keys)
                if (k.Source == source) stale.Add(k);
            foreach (var k in stale) s_Cooked.Remove(k);
            s_Assets.Clear();
        }

        public static ulong Resolve(AgesGeometryAsset asset, Mesh mesh, AgesGeometryKind kind, float margin, UnityEngine.Object context)
        {
            if (asset != null && asset.kind == kind && TryAsset(asset, mesh == null || asset.sourceMesh == mesh, context, out ulong id))
                return id;
            if (mesh == null) return 0;
            var key = new Key { Source = mesh, Kind = kind, Margin = margin };
            if (s_Cooked.TryGetValue(key, out id) && PhysSystem.HasGeometry(id)) return id;
            if (!mesh.isReadable && !Application.isEditor)
            {
                Debug.LogError($"[ages:phys] mesh '{mesh.name}' is not readable and has no cooked asset", context);
                return 0;
            }
            try
            {
                var blob = kind == AgesGeometryKind.Convex ? PhysCooker.CookConvex(mesh, margin) : PhysCooker.CookMesh(mesh);
                return s_Cooked[key] = Register(blob);
            }
            catch (Exception e)
            {
                Debug.LogError($"[ages:phys] could not cook '{mesh.name}': {e.Message}", context);
                return 0;
            }
        }

        public static ulong Resolve(AgesGeometryAsset asset, TerrainData terrain, UnityEngine.Object context)
        {
            if (asset != null && asset.kind == AgesGeometryKind.HeightField &&
                TryAsset(asset, terrain == null || asset.sourceTerrain == terrain, context, out ulong id))
                return id;
            if (terrain == null) return 0;
            var key = new Key { Source = terrain, Kind = AgesGeometryKind.HeightField };
            if (s_Cooked.TryGetValue(key, out id) && PhysSystem.HasGeometry(id)) return id;
            try { return s_Cooked[key] = Register(PhysCooker.CookTerrain(terrain)); }
            catch (Exception e)
            {
                Debug.LogError($"[ages:phys] could not cook terrain '{terrain.name}': {e.Message}", context);
                return 0;
            }
        }

        static ulong Register(byte[] blob)
        {
            ulong id = PhysSystem.NonZero(PhysCooker.HashBytes(blob));
            PhysSystem.EnsureGeometry(id, blob);
            return id;
        }

        static bool TryAsset(AgesGeometryAsset asset, bool sameSource, UnityEngine.Object context, out ulong id)
        {
            if (s_Assets.TryGetValue(asset, out id) && PhysSystem.HasGeometry(id)) return true;
            id = 0;
            if (!sameSource || !asset.IsCooked) return false;
#if UNITY_EDITOR
            // The editor can check cheaply enough once; players trust the build.
            bool hasSource = asset.kind == AgesGeometryKind.HeightField ? asset.sourceTerrain != null : asset.sourceMesh != null;
            if (hasSource && asset.IsStale) return false;
#endif
            try
            {
                id = asset.GeometryId;
                PhysSystem.EnsureGeometry(id, asset.Blob);
                s_Assets[asset] = id;
                return true;
            }
            catch (AgesException e)
            {
                // An older cook version: fall back to cooking the source.
                Debug.LogWarning($"[ages:phys] cooked asset '{asset.name}' was rejected ({e.Message}); cooking from the source", context);
                id = 0;
                return false;
            }
        }
    }
}
