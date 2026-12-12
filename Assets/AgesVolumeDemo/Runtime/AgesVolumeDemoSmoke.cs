// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The demo smoke is generated here at load instead of being stored in the scene: the cooked
// density is tens of megabytes, the recipe is a few numbers. Generation is deterministic
// (Perlin noise, no random numbers), so every load gives the same bytes.
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Volumetrics.Demo
{
    [ExecuteAlways, DefaultExecutionOrder(-100), RequireComponent(typeof(AgesSparseVolume))]
    public sealed class AgesVolumeDemoSmoke : MonoBehaviour
    {
        public int voxels = 128;
        public float extentMeters = 6.4f;
        public int detail = 3;
        public int frames = 72;
        public float framesPerSecond = 24f;

        static readonly Dictionary<string, AgesSparseVolumeAsset> s_Cache = new Dictionary<string, AgesSparseVolumeAsset>();

        public static void ClearCache() => s_Cache.Clear();

        /// <summary>The density for this recipe, generated once and shared by every volume that asks for it.</summary>
        public static AgesSparseVolumeAsset Get(int n, float extent, int detail, int count, float rate)
        {
            string key = $"{n}/{extent}/{detail}/{count}/{rate}";
            if (s_Cache.TryGetValue(key, out var cached) && cached != null) return cached;
            var asset = Build(n, extent / n, detail, count, rate);
            s_Cache[key] = asset;
            return asset;
        }

        public static AgesSparseVolumeAsset Build(int n, float voxel, int detail, int count, float rate)
        {
            var data = new float[count][];
            for (int f = 0; f < count; f++) data[f] = Smoke(n, voxel, f / (float)count, detail);
            var bytes = VolumeSystem.CookDensity(new Vector3Int(n, n, n), voxel, data, rate);
            var asset = ScriptableObject.CreateInstance<AgesSparseVolumeAsset>();
            asset.hideFlags = HideFlags.DontSave; // never serialised into a scene or asset
            asset.SetCooked(bytes);
            return asset;
        }

        void OnEnable()
        {
            var volume = GetComponent<AgesSparseVolume>();
            if (volume.asset == null || !volume.asset.IsCooked) volume.asset = Get(voxels, extentMeters, detail, frames, framesPerSecond);
        }

        // Rising billows of smoke; each blob lives for one cycle so the loop is seamless.
        public static float[] Smoke(int n, float voxel, float t, int detail)
        {
            var v = new float[n * n * n];
            float size = n * voxel;
            for (int z = 0, i = 0; z < n; z++)
            for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++, i++)
            {
                var p = new Vector3((x + 0.5f) * voxel - size * 0.5f, (y + 0.5f) * voxel, (z + 0.5f) * voxel - size * 0.5f);
                float d = 0f;
                for (int k = 0; k < 3; k++)
                {
                    float u = Mathf.Repeat(t + k / 3f, 1f);
                    var c = new Vector3(0.45f * Mathf.Sin(k * 2.1f + u * 3f), 0.8f + u * 4.2f, 0.45f * Mathf.Cos(k * 1.7f + u * 3f));
                    float r = 0.9f + 0.9f * u;
                    if ((p - c).magnitude > 1.8f * r) continue; // the density profile is zero out there
                    float noise = Mathf.PerlinNoise((p.x - c.x) * 2.2f + k * 5f, (p.z - c.z) * 2.2f - u * 3f)
                                * Mathf.PerlinNoise((p.y - c.y) * 2.2f + 9f + k, (p.x - c.x) * 2.2f + u * 2f);
                    float s = Mathf.Clamp01((1f - (p - c).magnitude / r + (noise - 0.3f) * 1.1f) * 2.5f) * Mathf.Sin(Mathf.PI * u);
                    if (detail > 0 && s > 0f)
                    {
                        // High-frequency erosion of the billow edges (two octaves, moving with the blob).
                        // detail 1: the octaves of the approved demo (9 and 21 cycles/m, above the 7.5 cycles/m
                        // Nyquist limit of a 6.7 cm grid). detail 2: kept under the 10 cycles/m limit of 5 cm voxels.
                        float fa = detail == 1 ? 9f : 5f, fb = detail == 1 ? 21f : 6.5f; // detail 3 is detail 2 moving with each blob
                        // detail 2 is anchored in space (smoke drifts through it), so cross-fading two keyframes
                        // does not blend two different fine patterns; detail 1 moves with each blob as before.
                        float ua = detail == 2 ? 0f : u, ka = detail == 2 ? 0f : k;
                        float a = Mathf.PerlinNoise(p.x * fa + ka * 3f, p.y * fa - ua * 6f) * Mathf.PerlinNoise(p.z * fa + 5f, p.y * fa + ua * 4f);
                        float b = Mathf.PerlinNoise(p.x * fb - 7f, p.z * fb + ua * 8f + ka) * Mathf.PerlinNoise(p.y * fb + 3f, p.x * fb + ka);
                        float erode = Mathf.Clamp01(1.8f * a + 1.2f * b);
                        s = Mathf.Clamp01((s - 0.6f * erode) / (1f - 0.6f * erode));
                        s = Mathf.SmoothStep(0f, 1f, Mathf.Clamp01((s - 0.12f) / 0.45f)); // steep edges
                    }
                    d = Mathf.Max(d, s);
                }
                v[i] = d;
            }
            return v;
        }
    }
}
