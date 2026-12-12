// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>Roof shape.</summary>
    public enum RoofShape { Gable, Shed, Flat }

    /// <summary>How much fence a yard gets.</summary>
    public enum FenceMode { None, Front, Full }

    /// <summary>Everything that defines one house. The same spec always builds the same house.</summary>
    [Serializable]
    public sealed class HouseSpec
    {
        [Range(1, 3), Tooltip("Number of floors.")] public int floors = 2;
        [Range(2, 8), Tooltip("Bays along the front (a bay is one kit module, 2 m by default).")] public int baysWide = 4;
        [Range(2, 6), Tooltip("Bays along the side.")] public int baysDeep = 3;
        [Tooltip("Roof shape: gable, shed (one slope) or flat.")] public RoofShape roof = RoofShape.Gable;
        [Tooltip("The front has a two-bay garage door.")] public bool garage = true;
        [Tooltip("The back has a door.")] public bool backDoor = true;
        [Range(0, 1), Tooltip("Chance that a bay on the ground floor has a window instead of plain wall.")] public float windowChance = 0.75f;
        [Tooltip("Picks the colors and the window and door positions.")] public int seed = 1;

        /// <summary>A random house that fits the width and depth available, from a seeded generator.</summary>
        public static HouseSpec Random(System.Random rng, float maxWidth, float maxDepth, float module, Vector2Int floorRange, float garageChance)
        {
            var spec = new HouseSpec { seed = rng.Next(1, int.MaxValue) };
            int maxBaysW = Mathf.Clamp(Mathf.FloorToInt(maxWidth / module), 2, 8);
            int maxBaysD = Mathf.Clamp(Mathf.FloorToInt(maxDepth / module), 2, 6);
            spec.baysWide = rng.Next(Mathf.Min(3, maxBaysW), maxBaysW + 1);
            spec.baysDeep = rng.Next(2, maxBaysD + 1);
            spec.floors = rng.Next(Mathf.Max(1, floorRange.x), Mathf.Max(floorRange.x, floorRange.y) + 1);
            spec.roof = (RoofShape)rng.Next(0, 3);
            if (spec.roof == RoofShape.Flat && rng.NextDouble() < 0.6) spec.roof = RoofShape.Gable;
            spec.garage = spec.baysWide >= 4 && rng.NextDouble() < garageChance;
            spec.backDoor = rng.NextDouble() < 0.8;
            spec.windowChance = 0.55f + (float)rng.NextDouble() * 0.4f;
            return spec;
        }

        public HouseSpec Clone() => (HouseSpec)MemberwiseClone();
    }
}
