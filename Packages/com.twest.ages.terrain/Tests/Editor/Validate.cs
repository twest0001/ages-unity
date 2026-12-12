// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch validator: -executeMethod Ages.Terrain.Tests.Validate.Run
using System;
using UnityEditor;
using UnityEngine;

namespace Ages.Terrain.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class Validate
    {
        static int s_Failures;

        static void Check(bool ok, string name, string detail = "")
        {
            if (ok) Debug.Log($"AGES-PASS terrain.{name} {detail}");
            else
            {
                s_Failures++;
                Debug.LogError($"AGES-FAIL terrain.{name} {detail}");
            }
        }

        public static void Run()
        {
            int failures = RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Runs every check and returns the number that failed.</summary>
        public static int RunChecks()
        {
            s_Failures = 0;
            try
            {
                Layouts();
                Behaviour();
            }
            catch (Exception e)
            {
                Check(false, "exception", e.ToString());
            }
            return s_Failures;
        }

        static void Layouts()
        {
            foreach (var (name, type, size) in AgesTerrainH.Structs)
                if (size != 0)
                    Check(Unity.Collections.LowLevel.Unsafe.UnsafeUtility.SizeOf(type) == size, $"layout.{name}");
        }

        static void Behaviour()
        {
            var asset = ScriptableObject.CreateInstance<AgesTerrainAsset>();
            asset.componentsX = asset.componentsY = 2;
            asset.subsectionVerts = 16;
            var heights = new ushort[asset.GridX * asset.GridY];
            for (int y = 0; y < asset.GridY; y++)
                for (int x = 0; x < asset.GridX; x++)
                    heights[y * asset.GridX + x] = (ushort)(32768 + 8 * x + 4 * y);
            asset.SetData(heights);
            var go = new GameObject("terrain validate");
            try
            {
                var terrain = go.AddComponent<AgesTerrainComponent>();
                terrain.SetAsset(asset);
                Check(terrain.IsCreated, "create", TerrainSystem.Error ?? "");
                var collider = go.AddComponent<AgesTerrainCollider>();
                collider.BuildAll();
                Physics.SyncTransforms();

                var probe = new Vector3(10.3f, 50f, 7.7f);
                bool hit = terrain.Raycast(new Ray(probe, Vector3.down), 100f, out var native);
                bool physical = Physics.Raycast(probe, Vector3.down, out var physics, 100f);
                Check(hit && physical && Mathf.Abs(native.position.y - physics.point.y) < 0.01f, "collider_vs_query",
                      $"native {native.position.y} physics {physics.point.y}");

                var all = new AgesTerrainRect { x = 0, y = 0, width = (uint)asset.GridX, height = (uint)asset.GridY };
                var before = terrain.ReadRegion(AgesTerrainH.AGES_TERRAIN_REGION_HEIGHTS, 0, all);
                var dirty = terrain.Apply(new AgesTerrainBrush
                {
                    op = AgesTerrainH.AGES_TERRAIN_BRUSH_RAISE,
                    center = new AgesVec3 { x = 10f, z = 10f },
                    radius = 5f,
                    falloff = 0.5f,
                    strength = 2f,
                });
                Check(dirty.flags == AgesTerrainH.AGES_TERRAIN_DIRTY_HEIGHTS, "edit");
                terrain.WriteRegion(AgesTerrainH.AGES_TERRAIN_REGION_HEIGHTS, 0, all, before);
                var after = terrain.ReadRegion(AgesTerrainH.AGES_TERRAIN_REGION_HEIGHTS, 0, all);
                Check(((ReadOnlySpan<byte>)before).SequenceEqual(after), "undo_restores_bytes");
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(go);
                UnityEngine.Object.DestroyImmediate(asset);
            }
        }
    }
}
