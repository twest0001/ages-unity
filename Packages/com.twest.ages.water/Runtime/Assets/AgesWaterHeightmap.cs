// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>Ground heights under the water, baked from a Unity Terrain.</summary>
    [CreateAssetMenu(menuName = "AGES/Water/Heightmap", fileName = "WaterHeightmap")]
    public sealed class AgesWaterHeightmap : ScriptableObject
    {
        public Vector3 origin;
        public float spacing = 1f;
        public int columns, rows;
        [HideInInspector] public float[] heights = Array.Empty<float>(); // [row * columns + column], world Y

        public int Version { get; private set; }

        public bool IsValid => columns >= 2 && rows >= 2 && spacing > 0f && heights != null &&
                               heights.Length == columns * rows;

        /// <summary>Columns run along +X, rows along +Z.</summary>
        public void Bake(Terrain terrain, float sampleSpacing)
        {
            var data = terrain.terrainData;
            var size = data.size;
            int limit = (int)AgesWaterH.AGES_WATER_MAX_TERRAIN_SIDE;
            spacing = Mathf.Max(sampleSpacing, Mathf.Max(size.x, size.z) / (limit - 1));
            columns = Mathf.Clamp(Mathf.FloorToInt(size.x / spacing) + 1, 2, limit);
            rows = Mathf.Clamp(Mathf.FloorToInt(size.z / spacing) + 1, 2, limit);
            origin = terrain.transform.position;
            heights = new float[columns * rows];
            for (int r = 0; r < rows; ++r)
                for (int c = 0; c < columns; ++c)
                    heights[r * columns + c] = origin.y + data.GetInterpolatedHeight(c * spacing / size.x, r * spacing / size.z);
            Version++;
        }
    }
}
