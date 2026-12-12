// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>
    /// A Unity terrain as a heightfield: heights, and the paint layers as weight
    /// attributes named after the terrain layers. Sculpting and painting update
    /// only the touched area.
    /// </summary>
    [AddComponentMenu("AGES/Procedural Graph/Terrain Source")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/TerrainSource.png")]
    public sealed unsafe class TerrainSource : ProceduralSource
    {
        [Tooltip("Empty uses the terrain on this object.")]
        public Terrain terrain;
        [Tooltip("Send the paint layers, so graphs can read them as attributes.")]
        public bool includeLayers = true;

        TerrainData _data;
        float[] _heights;          // [z * resolution + x], 0..1
        byte[][] _layers;          // resampled to the heightmap grid
        RectInt _dirtyHeights;     // empty: nothing
        bool _allHeights = true, _layersDirty = true;

        Terrain Target => terrain != null ? terrain : GetComponent<Terrain>();

        protected override void OnEnable()
        {
            _allHeights = _layersDirty = true;
            TerrainCallbacks.heightmapChanged += OnHeights;
            TerrainCallbacks.textureChanged += OnTextures;
            base.OnEnable();
        }

        protected override void OnDisable()
        {
            TerrainCallbacks.heightmapChanged -= OnHeights;
            TerrainCallbacks.textureChanged -= OnTextures;
            base.OnDisable();
        }

        protected override void OnValidate()
        {
            _allHeights = _layersDirty = true;
            base.OnValidate();
        }

        void OnHeights(Terrain changed, RectInt region, bool synched)
        {
            if (changed != Target) return;
            _dirtyHeights = _dirtyHeights.width == 0 ? region : Union(_dirtyHeights, region);
            MarkDirty();
        }

        void OnTextures(Terrain changed, string texture, RectInt region, bool synched)
        {
            if (changed != Target || texture != TerrainData.AlphamapTextureName) return;
            _layersDirty = true;
            MarkDirty();
        }

        static RectInt Union(RectInt a, RectInt b)
        {
            int x = Mathf.Min(a.xMin, b.xMin), y = Mathf.Min(a.yMin, b.yMin);
            return new RectInt(x, y, Mathf.Max(a.xMax, b.xMax) - x, Mathf.Max(a.yMax, b.yMax) - y);
        }

        public override void Poll()
        {
            base.Poll();
            var t = Target;
            var data = t != null ? t.terrainData : null;
            if (data == _data) return;
            _data = data;
            _allHeights = _layersDirty = true;
            MarkDirty();
        }

        public override void Push(PushContext context)
        {
            var t = Target;
            var data = t != null ? t.terrainData : null;
            if (data == null) return;
            int res = data.heightmapResolution;
            var size = data.size;
            var position = t.transform.position;

            bool regional = false;
            RectInt region = default;
            if (_allHeights || _heights == null || _heights.Length != res * res)
            {
                _heights = new float[res * res];
                Read(data, new RectInt(0, 0, res, res));
                _layersDirty = true;
            }
            else if (_dirtyHeights.width > 0)
            {
                region = _dirtyHeights;
                region.ClampToBounds(new RectInt(0, 0, res, res));
                Read(data, region);
                regional = !_layersDirty;
            }
            _allHeights = false;
            _dirtyHeights = default;
            if (_layersDirty)
            {
                _layers = includeLayers ? ReadLayers(data, res) : Array.Empty<byte[]>();
                _layersDirty = false;
            }

            var heights = new NativeArray<float>(_heights, Allocator.Temp);
            var layers = new NativeArray<AgesPcgHfLayer>(_layers.Length, Allocator.Temp);
            var weights = new NativeArray<byte>[_layers.Length];
            var terrainLayers = data.terrainLayers;
            for (int i = 0; i < _layers.Length; i++)
            {
                weights[i] = new NativeArray<byte>(_layers[i], Allocator.Temp);
                string name = i < terrainLayers.Length && terrainLayers[i] != null ? terrainLayers[i].name : $"Layer{i}";
                layers[i] = new AgesPcgHfLayer
                {
                    name_id = PcgSystem.RegisterName(name),
                    format = AgesPcgH.AGES_PCG_HF_LAYER_U8,
                    weights = AgesCore.ReadView(weights[i]),
                };
            }
            double spacingX = size.x / (res - 1), spacingZ = size.z / (res - 1);
            var desc = new AgesPcgHeightfieldDesc
            {
                size = (uint)sizeof(AgesPcgHeightfieldDesc),
                version = AgesPcgH.AGES_PCG_HEIGHTFIELD_DESC_VERSION,
                samples_x = (uint)res,
                samples_y = (uint)res,
                spacing_x = spacingX,
                spacing_y = spacingZ,
                height_scale = size.y,
                heights = AgesCore.ReadView(heights),
                layer_count = (uint)_layers.Length,
                layers = (AgesPcgHfLayer*)layers.GetUnsafePtr(),
            };
            // Terrains ignore rotation and scale.
            var transform = context.Transform(position, Quaternion.identity, Vector3.one);
            AgesPcgDbox hint = default;
            if (regional)
            {
                // One sample of slack: normals and bilinear reads reach the neighbours.
                hint.min = context.Position(position + new Vector3((float)((region.xMin - 1) * spacingX), 0, (float)((region.yMin - 1) * spacingZ)));
                hint.max = context.Position(position + new Vector3((float)(region.xMax * spacingX), size.y, (float)(region.yMax * spacingZ)));
            }
            context.Set(AgesPcgH.AGES_PCG_SOURCE_HEIGHTFIELD, &desc, transform, regional ? &hint : null);
            heights.Dispose();
            layers.Dispose();
            foreach (var w in weights) w.Dispose();
        }

        void Read(TerrainData data, RectInt r)
        {
            if (r.width <= 0 || r.height <= 0) return;
            var block = data.GetHeights(r.x, r.y, r.width, r.height); // [z, x]
            int res = data.heightmapResolution;
            for (int z = 0; z < r.height; z++)
                Buffer.BlockCopy(block, z * r.width * sizeof(float), _heights, ((r.y + z) * res + r.x) * sizeof(float),
                                 r.width * sizeof(float));
        }

        static byte[][] ReadLayers(TerrainData data, int res)
        {
            int count = data.alphamapLayers;
            if (count == 0) return Array.Empty<byte[]>();
            int w = data.alphamapWidth, h = data.alphamapHeight;
            var maps = data.GetAlphamaps(0, 0, w, h); // [z, x, layer]
            var result = new byte[count][];
            for (int l = 0; l < count; l++) result[l] = new byte[res * res];
            for (int z = 0; z < res; z++)
            {
                float fz = (float)z / (res - 1) * (h - 1);
                int z0 = (int)fz, z1 = Mathf.Min(z0 + 1, h - 1);
                float tz = fz - z0;
                for (int x = 0; x < res; x++)
                {
                    float fx = (float)x / (res - 1) * (w - 1);
                    int x0 = (int)fx, x1 = Mathf.Min(x0 + 1, w - 1);
                    float tx = fx - x0;
                    for (int l = 0; l < count; l++)
                    {
                        float a = maps[z0, x0, l] + (maps[z0, x1, l] - maps[z0, x0, l]) * tx;
                        float b = maps[z1, x0, l] + (maps[z1, x1, l] - maps[z1, x0, l]) * tx;
                        result[l][z * res + x] = (byte)Mathf.RoundToInt(Mathf.Clamp01(a + (b - a) * tz) * 255);
                    }
                }
            }
            return result;
        }
    }
}
