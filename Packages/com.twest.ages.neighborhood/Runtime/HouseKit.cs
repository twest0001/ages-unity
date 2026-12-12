// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>
    /// The parts and the look of a house: optional prefabs for walls, windows, doors, garages, fences, trees, poles and
    /// transformers, plus the module sizes and colors used when a part is left empty (then the builder uses plain primitives).
    /// A prefab's pivot is at the bottom centre of its piece, facing +Z, and it fits one module wide, one floor high.
    /// </summary>
    [CreateAssetMenu(fileName = "HouseKit", menuName = "AGES/Neighborhood/House Kit")]
    [HelpURL("Packages/com.twest.ages.neighborhood/Documentation~/index.md")]
    [Ages.EditorKit.AgesDefaultAsset("Neighborhood")]
    [Icon("Packages/com.twest.ages.neighborhood/Editor/Icons/HouseKit.png")]
    public sealed class HouseKit : ScriptableObject
    {
        [Header("Parts (empty: simple boxes)")]
        [Tooltip("A plain wall piece, one module wide and one floor high.")] public GameObject wallPrefab;
        [Tooltip("A wall piece with a window opening.")] public GameObject windowPrefab;
        [Tooltip("A wall piece with a door.")] public GameObject doorPrefab;
        [Tooltip("A garage door that is two modules wide.")] public GameObject garagePrefab;
        [Tooltip("One fence section, one module long.")] public GameObject fencePrefab;
        [Tooltip("Trees to scatter in yards. Empty: a trunk and a crown made of primitives.")] public GameObject[] treePrefabs = Array.Empty<GameObject>();
        [Tooltip("A power pole. Empty: a tall post with a cross arm.")] public GameObject polePrefab;
        [Tooltip("A pole-mounted transformer. Empty: a gray cylinder.")] public GameObject transformerPrefab;
        [Tooltip("Small things for yards (bins, chairs, toys). Placed with the seed.")] public GameObject[] yardProps = Array.Empty<GameObject>();

        [Tooltip("Measure each wall, window, door and garage prefab and scale it to fit one bay (pivot at the bottom center, front facing +Z). Turn off when your prefabs already match the module size.")]
        public bool fitPieces = true;

        [Header("Sizes")]
        [Min(1), Tooltip("Width of one wall bay in meters.")] public float moduleWidth = 2f;
        [Min(2), Tooltip("Height of one floor in meters.")] public float floorHeight = 2.8f;
        [Min(0.05f), Tooltip("Wall thickness in meters.")] public float wallThickness = 0.2f;
        [Tooltip("Window width as a share of the bay.")] [Range(0.3f, 0.9f)] public float windowWidthRatio = 0.6f;
        [Min(0.3f), Tooltip("Window height in meters.")] public float windowHeight = 1.1f;
        [Min(0), Tooltip("Height of the window sill above the floor in meters.")] public float windowSill = 0.9f;
        [Min(0.6f), Tooltip("Door width in meters.")] public float doorWidth = 0.95f;
        [Min(1.8f), Tooltip("Door height in meters.")] public float doorHeight = 2.1f;
        [Range(5, 50), Tooltip("Roof pitch in degrees.")] public float roofPitch = 28f;
        [Min(0), Tooltip("How far the roof reaches past the walls in meters.")] public float roofOverhang = 0.5f;
        [Min(0.3f), Tooltip("Fence height in meters.")] public float fenceHeight = 1.1f;
        [Min(4), Tooltip("Power pole height in meters.")] public float poleHeight = 9f;

        [Header("Colors (used for the simple boxes)")]
        [Tooltip("Wall colors; each house picks one with its seed.")] public Color[] wallColors =
        {
            new Color(0.93f, 0.9f, 0.82f), new Color(0.75f, 0.82f, 0.88f), new Color(0.86f, 0.78f, 0.68f),
            new Color(0.82f, 0.85f, 0.78f), new Color(0.9f, 0.82f, 0.82f),
        };
        [Tooltip("Roof colors; each house picks one with its seed.")] public Color[] roofColors = { new Color(0.35f, 0.25f, 0.22f), new Color(0.28f, 0.3f, 0.33f), new Color(0.5f, 0.28f, 0.22f) };
        [Tooltip("Front door colors; each house picks one with its seed.")] public Color[] doorColors = { new Color(0.4f, 0.15f, 0.12f), new Color(0.15f, 0.3f, 0.4f), new Color(0.2f, 0.4f, 0.25f) };
        [Tooltip("Color of window trim.")] public Color trimColor = new Color(0.97f, 0.97f, 0.95f);
        [Tooltip("Color of window glass.")] public Color glassColor = new Color(0.45f, 0.62f, 0.75f);
        [Tooltip("Color of garage doors.")] public Color garageColor = new Color(0.85f, 0.85f, 0.82f);
        [Tooltip("Color of fences, poles and tree trunks.")] public Color woodColor = new Color(0.45f, 0.32f, 0.2f);
        [Tooltip("Color of lawns.")] public Color lawnColor = new Color(0.32f, 0.5f, 0.24f);
        [Tooltip("Color of roads.")] public Color roadColor = new Color(0.2f, 0.2f, 0.22f);
        [Tooltip("Color of sidewalks, paths and foundations.")] public Color sidewalkColor = new Color(0.62f, 0.62f, 0.6f);
        [Tooltip("Color of tree crowns.")] public Color foliageColor = new Color(0.2f, 0.45f, 0.2f);

        static HouseKit s_Default;

        /// <summary>A kit with default values that lives in memory, for runtime generation without an asset.</summary>
        public static HouseKit Default
        {
            get
            {
                if (s_Default == null)
                {
                    s_Default = CreateInstance<HouseKit>();
                    s_Default.hideFlags = HideFlags.HideAndDontSave;
                }
                return s_Default;
            }
        }

        /// <summary>Color from an array by index (wrapping); white for an empty array.</summary>
        public static Color Pick(Color[] colors, int index) => colors == null || colors.Length == 0 ? Color.white : colors[((index % colors.Length) + colors.Length) % colors.Length];
    }
}
