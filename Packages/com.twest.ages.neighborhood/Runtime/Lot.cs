// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>One lot of a generated neighborhood. Marks the unit that streams in and out as a whole.</summary>
    [AddComponentMenu("AGES/Neighborhood/Lot")]
    [DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.neighborhood/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.neighborhood/Editor/Icons/Lot.png")]
    public sealed class Lot : MonoBehaviour
    {
        [Tooltip("Street number, from 0.")] public int street;
        [Tooltip("+1 for the lots on the north side of the street, -1 for the south side.")] public int side;
        [Tooltip("Position along the street, from 0.")] public int index;
        [Tooltip("Width of the lot in meters.")] public float width;
        [Tooltip("Depth of the lot in meters.")] public float depth;
        [Tooltip("Seed this lot was built from; the same seed rebuilds the same lot.")] public int seed;
        [Tooltip("The house on this lot.")] public HouseAuthoring house;

        /// <summary>Axis-aligned bounds of the lot in world space.</summary>
        public Bounds Bounds => new Bounds(transform.position + Vector3.up * 2f, new Vector3(width, 6f, depth));
    }
}
