// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>A grey or colour image in 8-bit RGBA, row 0 at the bottom (Unity's order).</summary>
    public sealed class Pixels
    {
        public int Width, Height;
        public Color32[] Data;
        public Pixels(int w, int h, Color32[] data) { Width = w; Height = h; Data = data; }
        public static Pixels Solid(int w, int h, Color32 c)
        {
            var d = new Color32[w * h];
            for (int i = 0; i < d.Length; i++) d[i] = c;
            return new Pixels(w, h, d);
        }
    }

    /// <summary>
    /// Packs separate PBR maps into the one mask map URP Lit reads: R metallic, G occlusion, B unused, A smoothness
    /// (one minus roughness). Also resamples and fixes normal maps. Pure pixel maths, no Unity assets.
    /// </summary>
    public static class MaskPacker
    {
        /// <summary>Nearest-or-bilinear resample to a new size.</summary>
        public static Pixels Resample(Pixels src, int w, int h)
        {
            if (src.Width == w && src.Height == h) return src;
            var d = new Color32[w * h];
            for (int y = 0; y < h; y++)
            {
                float fy = (y + 0.5f) * src.Height / h - 0.5f;
                int y0 = Mathf.Clamp(Mathf.FloorToInt(fy), 0, src.Height - 1), y1 = Mathf.Min(y0 + 1, src.Height - 1);
                float ty = Mathf.Clamp01(fy - y0);
                for (int x = 0; x < w; x++)
                {
                    float fx = (x + 0.5f) * src.Width / w - 0.5f;
                    int x0 = Mathf.Clamp(Mathf.FloorToInt(fx), 0, src.Width - 1), x1 = Mathf.Min(x0 + 1, src.Width - 1);
                    float tx = Mathf.Clamp01(fx - x0);
                    var a = Color32.Lerp(src.Data[y0 * src.Width + x0], src.Data[y0 * src.Width + x1], tx);
                    var b = Color32.Lerp(src.Data[y1 * src.Width + x0], src.Data[y1 * src.Width + x1], tx);
                    d[y * w + x] = Color32.Lerp(a, b, ty);
                }
            }
            return new Pixels(w, h, d);
        }

        /// <summary>
        /// Builds the mask. Each input may be null. <paramref name="packed"/> is an occlusion-roughness-metal map (R, G, B).
        /// Missing roughness uses <paramref name="defaultSmoothness"/>; missing metal is 0; missing occlusion is 1.
        /// <paramref name="glossInput"/> true means the "roughness" image is really smoothness and is used as it is.
        /// </summary>
        public static Pixels Pack(Pixels metal, Pixels occlusion, Pixels roughness, Pixels packed, bool glossInput, float defaultSmoothness)
        {
            int w = 1, h = 1;
            foreach (var p in new[] { metal, occlusion, roughness, packed })
                if (p != null) { w = Math.Max(w, p.Width); h = Math.Max(h, p.Height); }
            metal = metal == null ? null : Resample(metal, w, h);
            occlusion = occlusion == null ? null : Resample(occlusion, w, h);
            roughness = roughness == null ? null : Resample(roughness, w, h);
            packed = packed == null ? null : Resample(packed, w, h);
            byte defSmooth = (byte)Mathf.RoundToInt(Mathf.Clamp01(defaultSmoothness) * 255f);

            var d = new Color32[w * h];
            for (int i = 0; i < d.Length; i++)
            {
                byte m = 0, ao = 255, sm = defSmooth;
                if (packed != null) { ao = packed.Data[i].r; sm = (byte)(255 - packed.Data[i].g); m = packed.Data[i].b; }
                if (metal != null) m = metal.Data[i].r;
                if (occlusion != null) ao = occlusion.Data[i].r;
                if (roughness != null) sm = glossInput ? roughness.Data[i].r : (byte)(255 - roughness.Data[i].r);
                d[i] = new Color32(m, ao, 0, sm);
            }
            return new Pixels(w, h, d);
        }

        /// <summary>glTF metallic-roughness texture (G roughness, B metallic) plus an optional separate occlusion map.</summary>
        public static Pixels FromGltf(Pixels metalRough, Pixels occlusion)
        {
            int w = Math.Max(metalRough?.Width ?? 1, occlusion?.Width ?? 1), h = Math.Max(metalRough?.Height ?? 1, occlusion?.Height ?? 1);
            var mr = metalRough == null ? null : Resample(metalRough, w, h);
            var ao = occlusion == null ? null : Resample(occlusion, w, h);
            var d = new Color32[w * h];
            for (int i = 0; i < d.Length; i++)
                d[i] = new Color32(mr != null ? mr.Data[i].b : (byte)0, ao != null ? ao.Data[i].r : (byte)255, 0, mr != null ? (byte)(255 - mr.Data[i].g) : (byte)128);
            return new Pixels(w, h, d);
        }

        /// <summary>Flips the green channel: a DirectX normal map becomes an OpenGL one, which Unity expects.</summary>
        public static Pixels FlipGreen(Pixels normal)
        {
            var d = new Color32[normal.Data.Length];
            for (int i = 0; i < d.Length; i++)
            {
                var c = normal.Data[i];
                d[i] = new Color32(c.r, (byte)(255 - c.g), c.b, c.a);
            }
            return new Pixels(normal.Width, normal.Height, d);
        }

        /// <summary>Colour image with its alpha taken from the red channel of an opacity map.</summary>
        public static Pixels WithAlpha(Pixels color, Pixels opacity)
        {
            int w = Math.Max(color.Width, opacity.Width), h = Math.Max(color.Height, opacity.Height);
            var c = Resample(color, w, h);
            var o = Resample(opacity, w, h);
            var d = new Color32[w * h];
            for (int i = 0; i < d.Length; i++) d[i] = new Color32(c.Data[i].r, c.Data[i].g, c.Data[i].b, o.Data[i].r);
            return new Pixels(w, h, d);
        }
    }
}
