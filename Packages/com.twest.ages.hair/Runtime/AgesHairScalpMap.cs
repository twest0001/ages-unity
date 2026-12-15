// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Hair
{
    /// <summary>
    /// The scalp as a distance map for AGES/Hair/Strands Blended: the head surface's distance from a centre inside the skull, by direction, stored
    /// lat-long (u = longitude round the up axis, 0.5 = forward; v = angle down from up) in a single-channel float texture. With it the strand shader
    /// knows each strand point's height above the scalp and darkens the hair near the roots and under the outer layer, the depth a real head of hair
    /// has and a strand shader lit only by the hair's volume normal does not (the hair reads as one smooth painted shell).
    /// The frame maps the groom's local (rest) space into the map's: origin at the centre, axes right, up, forward.
    /// </summary>
    public static class AgesHairScalpMap
    {
        public const int Width = 128, Height = 64;

        /// <summary>Bakes the map from the head's triangles (world space). groomLocalToWorld is the rest transform of the groom's points.</summary>
        public static Texture2D Bake(Vector3[] worldVertices, int[] triangles, Vector3 centre, Vector3 right, Vector3 up, Vector3 forward,
                                     Matrix4x4 groomLocalToWorld, out Matrix4x4 frame)
        {
            var axes = Matrix4x4.identity;
            axes.SetRow(0, new Vector4(right.x, right.y, right.z, 0f));
            axes.SetRow(1, new Vector4(up.x, up.y, up.z, 0f));
            axes.SetRow(2, new Vector4(forward.x, forward.y, forward.z, 0f));
            frame = axes * Matrix4x4.Translate(-centre) * groomLocalToWorld;
            var toMap = axes * Matrix4x4.Translate(-centre);

            var radius = new float[Width * Height];
            for (int t = 0; t + 2 < triangles.Length; t += 3)
            {   // sampled every 2 mm or so across each triangle: a scalp's triangles can be large
                Vector3 a = toMap.MultiplyPoint3x4(worldVertices[triangles[t]]), b = toMap.MultiplyPoint3x4(worldVertices[triangles[t + 1]]),
                        c = toMap.MultiplyPoint3x4(worldVertices[triangles[t + 2]]);
                int steps = Mathf.Clamp(Mathf.CeilToInt(Mathf.Max((b - a).magnitude, (c - a).magnitude, (c - b).magnitude) / 0.002f), 1, 64);
                for (int i = 0; i <= steps; i++)
                    for (int j = 0; i + j <= steps; j++)
                    {
                        var q = a + (b - a) * (i / (float)steps) + (c - a) * (j / (float)steps);
                        int k = Texel(q);
                        if (k >= 0) radius[k] = Mathf.Max(radius[k], q.magnitude);
                    }
            }
            // directions the head does not cover (under the jaw, inside the neck) take their nearest neighbour's value
            for (int pass = 0; pass < 8; pass++)
            {
                var filled = (float[])radius.Clone(); bool any = false;
                for (int y = 0; y < Height; y++)
                    for (int x = 0; x < Width; x++)
                    {
                        if (radius[y * Width + x] > 0f) continue;
                        float m = 0f;
                        for (int dy = -1; dy <= 1; dy++)
                            for (int dx = -1; dx <= 1; dx++)
                            {
                                int yy = y + dy, xx = (x + dx + Width) % Width;
                                if (yy >= 0 && yy < Height) m = Mathf.Max(m, radius[yy * Width + xx]);
                            }
                        filled[y * Width + x] = m; any |= m > 0f;
                    }
                radius = filled;
                if (!any) break;
            }
            var tex = new Texture2D(Width, Height, TextureFormat.RFloat, false, true)
            {
                name = "AgesHairScalpMap", wrapModeU = TextureWrapMode.Repeat, wrapModeV = TextureWrapMode.Clamp, filterMode = FilterMode.Bilinear,
            };
            tex.SetPixelData(radius, 0);
            tex.Apply(false, false);
            return tex;
        }

        /// <summary>The texel of a direction in the map's frame (matches AgesHairScalpUV in the shader), or -1 for the centre itself.</summary>
        public static int Texel(Vector3 q)
        {
            float r = q.magnitude;
            if (r < 1e-6f) return -1;
            float u = Mathf.Atan2(q.x, q.z) / (2f * Mathf.PI) + 0.5f, v = Mathf.Acos(Mathf.Clamp(q.y / r, -1f, 1f)) / Mathf.PI;
            int x = Mathf.Clamp((int)(u * Width), 0, Width - 1), y = Mathf.Clamp((int)(v * Height), 0, Height - 1);
            return y * Width + x;
        }
    }
}
