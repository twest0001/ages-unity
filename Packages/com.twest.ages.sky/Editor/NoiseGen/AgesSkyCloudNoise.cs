// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The textures the cloud shaders read, generated from a seed. Plain C# with no
// Unity types. ShaderLibrary/Clouds/ages_sky_cloud_noise.hlsl is the same noise
// on the GPU (for regeneration at run time): change both together.
//
// Methods, implemented from their publications:
//   Gradient noise: Perlin, "Improving Noise", SIGGRAPH 2002.
//   Cellular noise: Worley, "A Cellular Texture Basis Function", SIGGRAPH 1996.
//   Perlin-Worley cloud shapes: Schneider, SIGGRAPH 2015.
//   Blue noise: Ulichney, "The void-and-cluster method", 1993.
using System;
using System.Threading.Tasks;

namespace Ages.Sky.Editor.NoiseGen
{
    public static class AgesSkyCloudNoise
    {
        public const int ShapeSize = 128;
        public const int DetailSize = 32;
        public const int CoverageSize = 512;
        public const int BlueNoiseSize = 128;

        const uint ShapeSalt = 0x53484150u;
        const uint DetailSalt = 0x44455441u;
        const uint CoverageSalt = 0x434F5645u;

        // Contrast of each texture: the raw range that maps to 0..1.
        const float ShapeLow = 0.45f, ShapeHigh = 0.95f;
        const float DetailLow = 0.20f, DetailHigh = 0.75f;
        const float CoverageLow = 0.25f, CoverageHigh = 0.85f;

        static ParallelOptions Parallelism => new ParallelOptions { MaxDegreeOfParallelism = 6 };

        /// <summary>size^3 texels, x fastest: Perlin noise lifted by Worley noise.</summary>
        public static byte[] Shape(uint seed, int size = ShapeSize)
        {
            uint key = Key(seed, ShapeSalt);
            return Volume(size, (u, v, w) =>
            {
                float perlin = Saturate(PerlinFbm(u, v, w, 4, 4, key) * 0.8f + 0.5f);
                float worley = WorleyFbm(u, v, w, 4, key + 100u);
                return Contrast(worley + perlin * (1.0f - worley), ShapeLow, ShapeHigh);
            });
        }

        /// <summary>size^3 texels, x fastest: inverted Worley noise.</summary>
        public static byte[] Detail(uint seed, int size = DetailSize)
        {
            uint key = Key(seed, DetailSalt);
            return Volume(size, (u, v, w) => Contrast(WorleyFbm(u, v, w, 2, key), DetailLow, DetailHigh));
        }

        /// <summary>size^2 texels, x fastest: where clouds are likely.</summary>
        public static byte[] Coverage(uint seed, int size = CoverageSize)
        {
            uint key = Key(seed, CoverageSalt);
            var texels = new byte[size * size];
            Parallel.For(0, size, Parallelism, y =>
            {
                for (int x = 0; x < size; x++)
                {
                    float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
                    float perlin = Saturate(PerlinFbm(u, v, 0.5f / 4.0f, 4, 5, key) * 0.9f + 0.5f);
                    float clumps = Worley2(u * 8.0f, v * 8.0f, 8, key + 100u);
                    texels[y * size + x] = ToByte(Contrast(perlin * 0.7f + clumps * 0.3f, CoverageLow, CoverageHigh));
                }
            });
            return texels;
        }

        /// <summary>size^2 texels holding each rank of a void-and-cluster dither array, scaled to a byte.</summary>
        public static byte[] BlueNoise(uint seed, int size = BlueNoiseSize)
        {
            int count = size * size;
            var field = new DitherField(size);

            int initial = Math.Max(1, count / 10);
            uint state = Pcg(seed ^ 0x424C5545u);
            for (int placed = 0; placed < initial;)
            {
                state = Pcg(state);
                int p = (int)(state % (uint)count);
                if (field.One[p]) continue;
                field.Set(p, true);
                placed++;
            }

            // Spread the initial points until moving the most crowded one changes nothing.
            for (int i = 0; i < count; i++)
            {
                int cluster = field.TightestCluster();
                field.Set(cluster, false);
                int hole = field.LargestVoid();
                field.Set(hole, true);
                if (hole == cluster) break;
            }

            var rank = new int[count];
            var prototype = (bool[])field.One.Clone();
            for (int ones = initial; ones > 0; ones--)
            {
                int cluster = field.TightestCluster();
                field.Set(cluster, false);
                rank[cluster] = ones - 1;
            }
            for (int p = 0; p < count; p++)
                if (prototype[p]) field.Set(p, true);
            // The Gaussian sums to a constant on a torus, so the largest void of the
            // ones is also the tightest cluster of the zeros: one rule finishes the array.
            for (int ones = initial; ones < count; ones++)
            {
                int hole = field.LargestVoid();
                field.Set(hole, true);
                rank[hole] = ones;
            }

            var texels = new byte[count];
            for (int p = 0; p < count; p++)
                texels[p] = (byte)(rank[p] * 256L / count);
            return texels;
        }

        sealed class DitherField
        {
            const int Radius = 9;
            const double Sigma = 1.9;

            public readonly bool[] One;
            readonly double[] _energy;
            readonly double[] _kernel = new double[(2 * Radius + 1) * (2 * Radius + 1)];
            readonly int _size;

            public DitherField(int size)
            {
                _size = size;
                One = new bool[size * size];
                _energy = new double[size * size];
                for (int y = -Radius; y <= Radius; y++)
                    for (int x = -Radius; x <= Radius; x++)
                        _kernel[(y + Radius) * (2 * Radius + 1) + x + Radius] = Math.Exp(-(x * x + y * y) / (2.0 * Sigma * Sigma));
            }

            public void Set(int p, bool one)
            {
                One[p] = one;
                double sign = one ? 1.0 : -1.0;
                int px = p % _size, py = p / _size;
                for (int y = -Radius; y <= Radius; y++)
                {
                    int row = ((py + y + _size) % _size) * _size;
                    for (int x = -Radius; x <= Radius; x++)
                        _energy[row + (px + x + _size) % _size] += sign * _kernel[(y + Radius) * (2 * Radius + 1) + x + Radius];
                }
            }

            public int TightestCluster()
            {
                int best = -1;
                double bestEnergy = double.NegativeInfinity;
                for (int p = 0; p < One.Length; p++)
                    if (One[p] && _energy[p] > bestEnergy) { best = p; bestEnergy = _energy[p]; }
                return best;
            }

            public int LargestVoid()
            {
                int best = -1;
                double bestEnergy = double.PositiveInfinity;
                for (int p = 0; p < One.Length; p++)
                    if (!One[p] && _energy[p] < bestEnergy) { best = p; bestEnergy = _energy[p]; }
                return best;
            }
        }

        // ---- noise ----------------------------------------------------------------

        static byte[] Volume(int size, Func<float, float, float, float> value)
        {
            var texels = new byte[size * size * size];
            Parallel.For(0, size, Parallelism, z =>
            {
                for (int y = 0; y < size; y++)
                    for (int x = 0; x < size; x++)
                        texels[(z * size + y) * size + x] =
                            ToByte(value((x + 0.5f) / size, (y + 0.5f) / size, (z + 0.5f) / size));
            });
            return texels;
        }

        static float Saturate(float v) => v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        static float Contrast(float v, float low, float high) => Saturate((v - low) / (high - low));
        static byte ToByte(float v) => (byte)(Saturate(v) * 255.0f + 0.5f);
        static float Lerp(float a, float b, float t) => a + (b - a) * t;
        static float Fade(float t) => t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);

        static uint Pcg(uint v)
        {
            unchecked
            {
                uint state = v * 747796405u + 2891336453u;
                uint word = ((state >> (int)((state >> 28) + 4u)) ^ state) * 277803737u;
                return (word >> 22) ^ word;
            }
        }

        static uint Key(uint seed, uint salt) => Pcg(unchecked(Pcg(seed) + salt));

        // PCG3 of a lattice cell that wraps every `period` cells.
        static void HashCell(int x, int y, int z, int period, uint key, out uint hx, out uint hy, out uint hz)
        {
            unchecked
            {
                hx = (uint)((x + period) % period) + key;
                hy = (uint)((y + period) % period) + key * 3u;
                hz = (uint)((z + period) % period) + key * 5u;
                hx = hx * 1664525u + 1013904223u;
                hy = hy * 1664525u + 1013904223u;
                hz = hz * 1664525u + 1013904223u;
                hx += hy * hz;
                hy += hz * hx;
                hz += hx * hy;
                hx ^= hx >> 16;
                hy ^= hy >> 16;
                hz ^= hz >> 16;
                hx += hy * hz;
                hy += hz * hx;
                hz += hx * hy;
            }
        }

        static float Unit(uint v) => (v >> 8) * (1.0f / 16777216.0f);

        static float Gradient(int x, int y, int z, int period, uint key, float dx, float dy, float dz)
        {
            HashCell(x, y, z, period, key, out uint hx, out _, out _);
            uint h = hx >> 28;
            float a = h < 8 ? dx : dy;
            float b = h < 4 ? dy : h == 12 || h == 14 ? dx : dz;
            return ((h & 1) != 0 ? -a : a) + ((h & 2) != 0 ? -b : b);
        }

        // Position in cells; about [-1, 1].
        static float Perlin(float x, float y, float z, int period, uint key)
        {
            int ix = (int)MathF.Floor(x), iy = (int)MathF.Floor(y), iz = (int)MathF.Floor(z);
            float fx = x - ix, fy = y - iy, fz = z - iz;
            float u = Fade(fx), v = Fade(fy), w = Fade(fz);
            float a = Lerp(Gradient(ix, iy, iz, period, key, fx, fy, fz),
                           Gradient(ix + 1, iy, iz, period, key, fx - 1, fy, fz), u);
            float b = Lerp(Gradient(ix, iy + 1, iz, period, key, fx, fy - 1, fz),
                           Gradient(ix + 1, iy + 1, iz, period, key, fx - 1, fy - 1, fz), u);
            float c = Lerp(Gradient(ix, iy, iz + 1, period, key, fx, fy, fz - 1),
                           Gradient(ix + 1, iy, iz + 1, period, key, fx - 1, fy, fz - 1), u);
            float d = Lerp(Gradient(ix, iy + 1, iz + 1, period, key, fx, fy - 1, fz - 1),
                           Gradient(ix + 1, iy + 1, iz + 1, period, key, fx - 1, fy - 1, fz - 1), u);
            return Lerp(Lerp(a, b, v), Lerp(c, d, v), w);
        }

        static float PerlinFbm(float u, float v, float w, int frequency, int octaves, uint key)
        {
            float sum = 0.0f, total = 0.0f, amplitude = 1.0f;
            for (int i = 0; i < octaves; i++)
            {
                int f = frequency << i;
                sum += amplitude * Perlin(u * f, v * f, w * f, f, unchecked(key + (uint)i));
                total += amplitude;
                amplitude *= 0.5f;
            }
            return sum / total;
        }

        // 1 at a feature point, 0 one cell away or further.
        static float Worley(float x, float y, float z, int period, uint key)
        {
            int ix = (int)MathF.Floor(x), iy = (int)MathF.Floor(y), iz = (int)MathF.Floor(z);
            float best = 1.0f;
            for (int dz = -1; dz <= 1; dz++)
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        HashCell(ix + dx, iy + dy, iz + dz, period, key, out uint hx, out uint hy, out uint hz);
                        float px = ix + dx + Unit(hx) - x;
                        float py = iy + dy + Unit(hy) - y;
                        float pz = iz + dz + Unit(hz) - z;
                        best = MathF.Min(best, px * px + py * py + pz * pz);
                    }
            return 1.0f - MathF.Sqrt(best);
        }

        static float Worley2(float x, float y, int period, uint key)
        {
            int ix = (int)MathF.Floor(x), iy = (int)MathF.Floor(y);
            float best = 1.0f;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++)
                {
                    HashCell(ix + dx, iy + dy, 0, period, key, out uint hx, out uint hy, out _);
                    float px = ix + dx + Unit(hx) - x;
                    float py = iy + dy + Unit(hy) - y;
                    best = MathF.Min(best, px * px + py * py);
                }
            return 1.0f - MathF.Sqrt(best);
        }

        static float WorleyFbm(float u, float v, float w, int frequency, uint key)
        {
            int f1 = frequency, f2 = frequency * 2, f4 = frequency * 4;
            return 0.625f * Worley(u * f1, v * f1, w * f1, f1, key) +
                   0.25f * Worley(u * f2, v * f2, w * f2, f2, unchecked(key + 1u)) +
                   0.125f * Worley(u * f4, v * f4, w * f4, f4, unchecked(key + 2u));
        }
    }
}
