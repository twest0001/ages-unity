// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>
    /// Runs the ecosystem simulation over a grid of tiles centred on this object,
    /// drops the result onto colliders and fills one foliage renderer per type.
    /// </summary>
    [AddComponentMenu("AGES/Wind/Foliage Patch")]
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    public unsafe class FoliagePatch : MonoBehaviour
    {
        [Tooltip("Ecosystem that defines which plants grow and how they spread.")]
        public FoliageEcosystem ecosystem;
        [Min(1)] public float tileSize = 50f;
        [Tooltip("Number of tiles along x and z around this object.")]
        public Vector2Int tiles = Vector2Int.one;
        [Tooltip("Random seed; the same seed gives the same foliage.")]
        public int seed = 1;
        [Min(0.1f)] public float cellSize = 2f;
        [Tooltip("Rays start this far above the patch and end this far below it.")]
        [Min(1)] public float rayHeight = 100f;
        [Tooltip("Physics layers the foliage is dropped onto.")]
        public LayerMask ground = ~0;
        [Min(1)] public int maxInstancesPerTile = 100000;

        [Tooltip("Renderers that draw the foliage, one per plant type; filled by the patch.")]
        [SerializeField] List<WindFoliageRenderer> m_Renderers = new();

        void OnDrawGizmosSelected()
        {
            if (tileSize <= 0f || tiles.x < 1 || tiles.y < 1) return;
            var c = transform.position;
            var wire = new Color(0.6f, 0.9f, 0.4f, 0.9f);
            var fill = new Color(0.6f, 0.9f, 0.4f, 0.08f);
            // The ray range: rays start rayHeight above the patch and end rayHeight below it.
            var area = new Vector3(tiles.x * tileSize, rayHeight * 2f, tiles.y * tileSize);
            Gizmos.color = fill;
            Gizmos.DrawCube(c, area);
            Gizmos.color = wire;
            Gizmos.DrawWireCube(c, area);
            // Tile outlines on the patch plane; skipped for very large grids.
            if (tiles.x * tiles.y > 1024) return;
            var corner = c - new Vector3(tiles.x, 0f, tiles.y) * (tileSize * 0.5f);
            for (int ty = 0; ty < tiles.y; ty++)
            for (int tx = 0; tx < tiles.x; tx++)
                Gizmos.DrawWireCube(corner + new Vector3((tx + 0.5f) * tileSize, 0f, (ty + 0.5f) * tileSize),
                    new Vector3(tileSize, 0f, tileSize));
        }

        public void Clear()
        {
            foreach (var r in m_Renderers)
            {
                if (!r) continue;
                if (Application.isPlaying) Destroy(r.gameObject);
                else DestroyImmediate(r.gameObject);
            }
            m_Renderers.Clear();
        }

        /// <summary>Returns the number of plants placed, or -1 on failure.</summary>
        public int Generate()
        {
            if (!ecosystem || ecosystem.types == null || ecosystem.types.Length == 0) return -1;
            if (!WindSystem.TryGetBackend(out var b)) return -1;
            int typeCount = Mathf.Min(ecosystem.types.Length, (int)AgesWindH.AGES_WIND_MAX_FOLIAGE_TYPES);
            var types = new NativeArray<AgesWindFoliageType>(typeCount, Allocator.Temp);
            for (int i = 0; i < typeCount; i++) types[i] = ecosystem.types[i].ToNative();
            var typePointer = (AgesWindFoliageType*)Unity.Collections.LowLevel.Unsafe.NativeArrayUnsafeUtility.GetUnsafePtr(types);

            var placed = new List<WindFoliageRenderer.Placement>[typeCount];
            for (int i = 0; i < typeCount; i++) placed[i] = new List<WindFoliageRenderer.Placement>();
            var neighbours = new List<AgesWindFoliageInstance>();
            int total = 0;
            var corner = transform.position - new Vector3(tiles.x, 0, tiles.y) * (tileSize * 0.5f);

            for (int ty = 0; ty < tiles.y; ty++)
            for (int tx = 0; tx < tiles.x; tx++)
            {
                var tile = new AgesWindTileDesc
                {
                    size = (uint)sizeof(AgesWindTileDesc),
                    version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                    origin = WindMath.ToNative(corner + new Vector3(tx * tileSize, 0, ty * tileSize)),
                    tile_size = tileSize,
                    cell_size = cellSize,
                    seed = unchecked((uint)(seed * 73856093 ^ tx * 19349663 ^ ty * 83492791)),
                    max_steps = -1,
                    max_instances = (uint)maxInstancesPerTile,
                };
                var instances = Simulate(b, typePointer, typeCount, tile, neighbours);
                if (instances == null) return -1;
                if (instances.Length > 0) total += Place(b, typePointer, typeCount, tile, instances, placed);
                foreach (var instance in instances)
                {
                    var blocker = instance;
                    blocker.flags |= AgesWindH.AGES_WIND_FOLIAGE_BLOCKER;
                    neighbours.Add(blocker);
                }
            }

            Clear();
            for (int i = 0; i < typeCount; i++)
            {
                var type = ecosystem.types[i];
                if (placed[i].Count == 0 || !type.species) continue;
                var child = new GameObject($"Foliage {i} {type.species.name}");
                child.transform.SetParent(transform, false);
                var renderer = child.AddComponent<WindFoliageRenderer>();
                renderer.species = type.species;
                renderer.material = type.material;
                renderer.SetInstances(placed[i]);
                m_Renderers.Add(renderer);
            }
            return total;
        }

        AgesWindFoliageInstance[] Simulate(in WindBackend b, AgesWindFoliageType* types, int typeCount,
                                           AgesWindTileDesc tile, List<AgesWindFoliageInstance> neighbours)
        {
            var blockers = neighbours.ToArray();
            var result = new AgesWindFoliageInstance[1024];
            for (int attempt = 0; attempt < 2; attempt++)
            {
                uint count = 0;
                int r;
                fixed (AgesWindFoliageInstance* blocked = blockers)
                fixed (AgesWindFoliageInstance* output = result)
                    r = b.api.foliage_simulate(b.ctx, types, (uint)typeCount, &tile, blocked, (uint)blockers.Length,
                        output, (uint)result.Length, &count);
                if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
                {
                    result = new AgesWindFoliageInstance[count];
                    continue;
                }
                if (!WindSystem.Succeeded(r, "foliage_simulate")) return null;
                System.Array.Resize(ref result, (int)count);
                return result;
            }
            return null;
        }

        int Place(in WindBackend b, AgesWindFoliageType* types, int typeCount, AgesWindTileDesc tile,
                  AgesWindFoliageInstance[] instances, List<WindFoliageRenderer.Placement>[] placed)
        {
            int n = instances.Length;
            var commands = new NativeArray<RaycastCommand>(n, Allocator.TempJob);
            var results = new NativeArray<RaycastHit>(n, Allocator.TempJob);
            var query = new QueryParameters(ground);
            for (int i = 0; i < n; i++)
            {
                var from = WindMath.ToUnity(instances[i].position) + Vector3.up * rayHeight;
                commands[i] = new RaycastCommand(from, Vector3.down, query, rayHeight * 2f);
            }
            RaycastCommand.ScheduleBatch(commands, results, 32).Complete();

            var hits = new AgesWindGroundHit[n];
            for (int i = 0; i < n; i++)
            {
                var hit = results[i];
                bool found = EntityId.ToULong(hit.colliderEntityId) != 0;
                hits[i] = new AgesWindGroundHit
                {
                    position = WindMath.ToNative(hit.point),
                    hit = found ? 1u : 0u,
                    normal = WindMath.ToNative(found ? hit.normal : Vector3.up),
                };
            }
            commands.Dispose();
            results.Dispose();

            var transforms = new AgesTransform[n];
            var source = new uint[n];
            uint count = 0;
            int r;
            fixed (AgesWindFoliageInstance* instance = instances)
            fixed (AgesWindGroundHit* hit = hits)
            fixed (AgesTransform* output = transforms)
            fixed (uint* from = source)
                r = b.api.foliage_place(b.ctx, types, (uint)typeCount, &tile, instance, hit, (uint)n, output, from, &count);
            if (!WindSystem.Succeeded(r, "foliage_place")) return 0;
            for (int i = 0; i < count; i++)
            {
                var t = transforms[i];
                placed[instances[source[i]].type].Add(new WindFoliageRenderer.Placement
                {
                    position = WindMath.ToUnity(t.pos),
                    rotation = WindMath.ToUnity(t.rot),
                    scale = t.scale.x,
                });
            }
            return (int)count;
        }
    }
}
