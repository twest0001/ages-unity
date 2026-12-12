// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>How a neighborhood is laid out. Every number is deterministic for a seed.</summary>
    [Serializable]
    public sealed class StreetSettings
    {
        [Tooltip("The same seed always gives the same streets, lots and houses.")] public int seed = 1;
        [Range(1, 6), Tooltip("Number of parallel streets.")] public int streets = 1;
        [Range(1, 16), Tooltip("Lots on each side of a street.")] public int lotsPerSide = 4;
        [Tooltip("Narrowest and widest lot in meters.")] public Vector2 lotWidth = new Vector2(15f, 21f);
        [Min(14), Tooltip("Lot depth from the street to the back fence in meters.")] public float lotDepth = 28f;
        [Min(3), Tooltip("Width of the road in meters.")] public float roadWidth = 8f;
        [Min(0), Tooltip("Width of the sidewalk on each side in meters.")] public float sidewalkWidth = 2f;
        [Tooltip("Smallest and largest distance of a house front from the street edge in meters.")] public Vector2 setback = new Vector2(5f, 9f);
        [Tooltip("Fewest and most floors per house.")] public Vector2Int floors = new Vector2Int(1, 2);
        [Range(0, 1), Tooltip("Chance that a house has a garage.")] public float garageChance = 0.5f;
        [Range(0, 1), Tooltip("Chance that a yard has a fence.")] public float fenceChance = 0.5f;
        [Tooltip("Fewest and most trees per yard.")] public Vector2Int trees = new Vector2Int(1, 3);
        [Min(8), Tooltip("Distance between power poles in meters.")] public float poleSpacing = 30f;
        [Min(1), Tooltip("Every how many poles one carries a transformer.")] public int transformerEvery = 3;
        [Min(0), Tooltip("How far a power line sags between poles in meters.")] public float lineSag = 0.6f;
    }

    /// <summary>One lot: where it is, how it faces, and what stands on it.</summary>
    public sealed class LotPlan
    {
        public int street, side, index, seed;
        /// <summary>Centre of the lot on the ground, relative to the neighborhood.</summary>
        public Vector3 center;
        /// <summary>Yaw in degrees so that the lot's +Z faces the road.</summary>
        public float yaw;
        public float width, depth, setback;
        public HouseSpec house;
        public float houseOffsetX;
        public FenceMode fence;
        public int trees;

        public Quaternion Rotation => Quaternion.Euler(0, yaw, 0);
        public string Name => $"Lot {street + 1}{(side > 0 ? "N" : "S")}{index + 1}";
    }

    /// <summary>One power pole.</summary>
    public sealed class PolePlan
    {
        public int street, index;
        public Vector3 position;
        public float yaw;
        public bool transformer;
    }

    /// <summary>One street's road and the extent of its lots.</summary>
    public sealed class RoadPlan
    {
        public int street;
        public Vector3 center;
        public float length, width, sidewalk;
    }

    /// <summary>The complete plan of a neighborhood: nothing is built yet, so it can be previewed and tested.</summary>
    public sealed class NeighborhoodPlan
    {
        public readonly List<RoadPlan> roads = new List<RoadPlan>();
        public readonly List<LotPlan> lots = new List<LotPlan>();
        public readonly List<PolePlan> poles = new List<PolePlan>();
    }

    /// <summary>Lays out streets, lots, houses and poles from a seed.</summary>
    public static class StreetLayout
    {
        /// <summary>A stable integer from a seed and some indices (no string hashing, so it is the same on every platform).</summary>
        public static int Mix(int seed, int a, int b = 0, int c = 0)
        {
            unchecked
            {
                uint h = (uint)seed * 2654435761u;
                h ^= (uint)a * 40503u + 0x9E3779B9u; h *= 2246822519u;
                h ^= (uint)b * 668265263u + 0x7F4A7C15u; h *= 3266489917u;
                h ^= (uint)c * 374761393u + 0x1B873593u; h *= 2654435761u;
                h ^= h >> 15;
                return (int)(h & 0x7FFFFFFF);
            }
        }

        /// <summary>Plans the neighborhood. House sizes fit their lots with a clear strip at the sides and back.</summary>
        public static NeighborhoodPlan Plan(StreetSettings s, HouseKit kit)
        {
            kit = kit != null ? kit : HouseKit.Default;
            var plan = new NeighborhoodPlan();
            float module = kit.moduleWidth;
            float half = s.roadWidth * 0.5f;
            float spacing = s.roadWidth + 2 * s.sidewalkWidth + 2 * s.lotDepth + 12f;

            for (int st = 0; st < s.streets; st++)
            {
                float z0 = st * spacing;
                float length = 0f;
                for (int sideIndex = 0; sideIndex < 2; sideIndex++)
                {
                    int side = sideIndex == 0 ? 1 : -1;
                    float x = 0f;
                    for (int i = 0; i < s.lotsPerSide; i++)
                    {
                        var rng = new System.Random(Mix(s.seed, st, sideIndex, i));
                        float w = Mathf.Lerp(s.lotWidth.x, Mathf.Max(s.lotWidth.x, s.lotWidth.y), (float)rng.NextDouble());
                        float setback = Mathf.Lerp(s.setback.x, Mathf.Max(s.setback.x, s.setback.y), (float)rng.NextDouble());
                        float maxW = w - 3f;
                        float maxD = s.lotDepth - setback - 4f;
                        var spec = HouseSpec.Random(rng, maxW, maxD, module, s.floors, s.garageChance);
                        float houseW = spec.baysWide * module;
                        float slack = Mathf.Max(0, w - houseW - 3f);
                        var lot = new LotPlan
                        {
                            street = st, side = side, index = i, seed = Mix(s.seed, st, sideIndex, i + 1000),
                            width = w, depth = s.lotDepth, setback = setback, house = spec,
                            houseOffsetX = ((float)rng.NextDouble() - 0.5f) * slack,
                            fence = rng.NextDouble() < s.fenceChance ? (rng.NextDouble() < 0.5 ? FenceMode.Front : FenceMode.Full) : FenceMode.None,
                            trees = rng.Next(Mathf.Min(s.trees.x, s.trees.y), Mathf.Max(s.trees.x, s.trees.y) + 1),
                            center = new Vector3(x + w * 0.5f, 0, z0 + side * (half + s.sidewalkWidth + s.lotDepth * 0.5f)),
                            // A lot on the +Z side faces back toward the road (-Z), the other side faces +Z.
                            yaw = side > 0 ? 180f : 0f,
                        };
                        plan.lots.Add(lot);
                        x += w;
                    }
                    length = Mathf.Max(length, x);
                }
                plan.roads.Add(new RoadPlan { street = st, center = new Vector3(length * 0.5f, 0, z0), length = length, width = s.roadWidth, sidewalk = s.sidewalkWidth });

                // Poles stand at the edge of the sidewalk on the +Z side, facing the road.
                int n = Mathf.Max(2, Mathf.FloorToInt(length / s.poleSpacing) + 1);
                for (int p = 0; p < n; p++)
                {
                    float px = Mathf.Min(p * s.poleSpacing, length);
                    plan.poles.Add(new PolePlan
                    {
                        street = st, index = p, yaw = 180f,
                        position = new Vector3(px, 0, z0 + half + s.sidewalkWidth * 0.5f),
                        transformer = p % Mathf.Max(1, s.transformerEvery) == 0,
                    });
                }
            }
            return plan;
        }

        /// <summary>Bounds of the lot on the ground (XZ), for overlap checks.</summary>
        public static Rect Footprint(LotPlan lot)
        {
            // Lots are axis-aligned boxes; a 180° yaw keeps them axis-aligned.
            return new Rect(lot.center.x - lot.width * 0.5f, lot.center.z - lot.depth * 0.5f, lot.width, lot.depth);
        }
    }
}
