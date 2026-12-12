// Coverage-preserving alpha mips for masked (alpha-tested) virtual geometry materials.
using System;
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>
    /// Box-filtered mips of an alpha-tested texture lose coverage: averaged alpha falls below the cutoff, so far leaves
    /// thin out into speckles. This rebuilds each mip from the one above and scales its alpha so that the same fraction
    /// of texels passes the cutoff as in mip 0 (the approach of Castaño, "Computing alpha mipmaps", 2010; what
    /// TextureImporter.mipMapsPreserveCoverage does on import). Use it for textures made at runtime or in code; imported
    /// textures can set mipMapsPreserveCoverage and alphaTestReferenceValue instead.
    /// </summary>
    public static class VGAlphaCoverage
    {
        /// <summary>Fraction of pixels whose alpha x scale is at least cutoff (alpha in 0..1).</summary>
        public static float Coverage(Color32[] pixels, float cutoff, float scale = 1f)
        {
            if (pixels == null || pixels.Length == 0) return 0f;
            int threshold = Mathf.CeilToInt(cutoff * 255f - 1e-3f); // alpha byte a passes iff a / 255 * scale >= cutoff
            int pass = 0;
            foreach (var p in pixels) if (p.a * scale >= threshold) pass++;
            return pass / (float)pixels.Length;
        }

        /// <summary>The alpha scale that makes <paramref name="pixels"/> cover <paramref name="target"/> (bisection; coverage rises with scale).</summary>
        public static float ScaleFor(Color32[] pixels, float cutoff, float target)
        {
            float lo = 0f, hi = 1f;
            while (Coverage(pixels, cutoff, hi) < target && hi < 256f) hi *= 2f;
            for (int i = 0; i < 24; i++)
            {
                float mid = 0.5f * (lo + hi);
                if (Coverage(pixels, cutoff, mid) < target) lo = mid; else hi = mid;
            }
            return hi;
        }

        /// <summary>
        /// Rewrites mips 1.. of an uncompressed, readable RGBA32 texture with mipmaps: box filter from the mip above, alpha
        /// scaled to keep mip 0's coverage at <paramref name="cutoff"/>. Applies the texture (keeps it readable).
        /// Returns the coverage of each mip after the change.
        /// </summary>
        public static float[] PreserveCoverage(Texture2D texture, float cutoff)
        {
            if (texture == null) throw new ArgumentNullException(nameof(texture));
            if (texture.format != TextureFormat.RGBA32 || !texture.isReadable)
                throw new ArgumentException($"{texture.name}: needs a readable RGBA32 texture, is {texture.format}");
            int mips = texture.mipmapCount;
            var result = new float[mips];
            var above = texture.GetPixels32(0);
            int w = texture.width, h = texture.height;
            float target = result[0] = Coverage(above, cutoff);
            for (int m = 1; m < mips; m++)
            {
                int mw = Mathf.Max(1, w >> 1), mh = Mathf.Max(1, h >> 1);
                var pixels = Downsample(above, w, h, mw, mh);
                above = (Color32[])pixels.Clone(); // the next level filters the unscaled alpha
                float scale = ScaleFor(pixels, cutoff, target);
                for (int i = 0; i < pixels.Length; i++)
                    pixels[i].a = (byte)Mathf.Min(255, Mathf.RoundToInt(pixels[i].a * scale));
                texture.SetPixels32(pixels, m);
                result[m] = Coverage(pixels, cutoff);
                w = mw; h = mh;
            }
            texture.Apply(false, false);
            return result;
        }

        static Color32[] Downsample(Color32[] src, int w, int h, int dw, int dh)
        {
            var dst = new Color32[dw * dh];
            for (int y = 0; y < dh; y++)
            for (int x = 0; x < dw; x++)
            {
                int r = 0, g = 0, b = 0, a = 0, n = 0;
                for (int dy = 0; dy < 2; dy++)
                for (int dx = 0; dx < 2; dx++)
                {
                    int sx = Mathf.Min(2 * x + dx, w - 1), sy = Mathf.Min(2 * y + dy, h - 1);
                    var p = src[sy * w + sx];
                    r += p.r; g += p.g; b += p.b; a += p.a; n++;
                }
                dst[y * dw + x] = new Color32((byte)((r + n / 2) / n), (byte)((g + n / 2) / n), (byte)((b + n / 2) / n), (byte)((a + n / 2) / n));
            }
            return dst;
        }
    }
}
