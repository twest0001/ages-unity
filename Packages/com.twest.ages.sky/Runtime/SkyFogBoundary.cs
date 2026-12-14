// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky
{
    /// <summary>
    /// The world-anchored boundary fog of <see cref="SkyFogBoundarySettings"/>, evaluated on the CPU exactly as
    /// ShaderLibrary/ages_sky_fog_boundary.hlsl does on the GPU (same segments, same sample count), plus the packing
    /// of its shader constants.
    /// </summary>
    /// <remarks>
    /// Density at a point: <c>densityPerM * ramp * 2^(-heightFalloffPerM * max(y - fogBaseY, 0))</c>, where ramp is 0
    /// inside the box and rises linearly to 1 at <c>falloffM</c> outside it (distance measured per axis, so the
    /// corners are square). Along a ray the fully dense parts are integrated exactly and the ramp parts with
    /// <see cref="RampSamples"/> midpoint samples each. Transmittance is <c>exp(-optical depth)</c>, held above
    /// <c>1 - maxOpacity</c>.
    /// </remarks>
    public static class SkyFogBoundary
    {
        /// <summary>Midpoint samples per ramp segment; the shader uses the same number.</summary>
        public const int RampSamples = 8;

        const float Ln2 = 0.69314718f;

        /// <summary>Fraction of light (0..1) that crosses the boundary fog between two world points.</summary>
        public static float Transmittance(SkyFogBoundarySettings b, float fogBaseY, Vector3 from, Vector3 to)
        {
            if (b == null || !b.enabled || b.densityPerM <= 0f) return 1f;
            float depth = OpticalDepth(b, fogBaseY, from, to);
            return Mathf.Max(Mathf.Exp(-depth), 1f - Mathf.Clamp01(b.maxOpacity));
        }

        /// <summary>Optical depth of the boundary fog between two world points.</summary>
        public static float OpticalDepth(SkyFogBoundarySettings b, float fogBaseY, Vector3 from, Vector3 to)
        {
            if (b == null || !b.enabled || b.densityPerM <= 0f) return 0f;
            Pack(b, fogBaseY, from, out var A, out var B, out var C);
            return OpticalDepthCR(A, B, C, to - from);
        }

        /// <summary>
        /// The shader constants for a camera at <paramref name="cameraPosition"/>: A = box centre relative to the
        /// camera (xyz) and falloff (w); B = half size X, half size Z, density, height falloff; C = fog base height
        /// relative to the camera, smallest transmittance, 1 when on, cloud horizon fade in radians.
        /// </summary>
        public static void Pack(SkyFogBoundarySettings b, float fogBaseY, Vector3 cameraPosition,
                                out Vector4 A, out Vector4 B, out Vector4 C, float cloudHorizonFadeDeg = 0f)
            => Pack(b, fogBaseY, cameraPosition, out A, out B, out C, out _, cloudHorizonFadeDeg);

        /// <summary>As above, plus D: x = horizon colour (0 the height fog's colour, 1 the atmosphere's horizon colour).</summary>
        public static void Pack(SkyFogBoundarySettings b, float fogBaseY, Vector3 cameraPosition,
                                out Vector4 A, out Vector4 B, out Vector4 C, out Vector4 D, float cloudHorizonFadeDeg = 0f)
        {
            D = new Vector4(b != null ? Mathf.Clamp01(b.horizonColor) : 0f, 0f, 0f, 0f);
            bool on = b != null && b.enabled && b.densityPerM > 0f;
            var center = b != null ? b.center - cameraPosition : Vector3.zero;
            A = new Vector4(center.x, center.y, center.z, b != null ? Mathf.Max(b.falloffM, 0.01f) : 1f);
            B = b != null
                ? new Vector4(Mathf.Max(b.halfSizeM.x, 0f), Mathf.Max(b.halfSizeM.y, 0f), Mathf.Max(b.densityPerM, 0f), Mathf.Max(b.heightFalloffPerM, 0f))
                : Vector4.zero;
            C = new Vector4(fogBaseY - cameraPosition.y, b != null ? 1f - Mathf.Clamp01(b.maxOpacity) : 1f, on ? 1f : 0f,
                            Mathf.Clamp(cloudHorizonFadeDeg, 0f, 89f) * Mathf.Deg2Rad);
        }

        // ---- the same steps as the shader, in camera-relative space ----

        internal static float OpticalDepthCR(Vector4 A, Vector4 B, Vector4 C, Vector3 P)
        {
            if (C.z < 0.5f) return 0f;
            float length = P.magnitude;
            if (length < 1e-4f) return 0f;
            float f = A.w;
            Slab(A, P, B.x, B.y, out float tIn, out float tOut);
            Slab(A, P, B.x + f, B.y + f, out float ta, out float tb);
            float depth;
            if (ta >= tb) depth = Dense(0f, 1f, P, length, B, C);
            else
            {
                depth = Dense(0f, ta, P, length, B, C) + Dense(tb, 1f, P, length, B, C);
                if (tIn >= tOut) depth += Ramp(ta, tb, P, length, A, B, C);
                else depth += Ramp(ta, tIn, P, length, A, B, C) + Ramp(tOut, tb, P, length, A, B, C);
            }
            return depth * B.z;
        }

        // Where the ray from the camera (t = 0) to P (t = 1) is within half sizes hx, hz of the centre, clipped to [0, 1];
        // empty when t0 >= t1.
        static void Slab(Vector4 A, Vector3 P, float hx, float hz, out float t0, out float t1)
        {
            t0 = 0f; t1 = 1f;
            Axis(P.x, A.x, hx, ref t0, ref t1);
            Axis(P.z, A.z, hz, ref t0, ref t1);
        }

        static void Axis(float d, float c, float h, ref float t0, ref float t1)
        {
            if (Mathf.Abs(d) < 1e-6f)
            {
                if (Mathf.Abs(c) > h) { t0 = 1f; t1 = 0f; }
                return;
            }
            float a = (c - h) / d, b = (c + h) / d;
            t0 = Mathf.Max(t0, Mathf.Min(a, b));
            t1 = Mathf.Min(t1, Mathf.Max(a, b));
        }

        // Fully dense part (ramp = 1) from t0 to t1, exact; split where the ray crosses the base height.
        static float Dense(float t0, float t1, Vector3 P, float length, Vector4 B, Vector4 C)
        {
            if (t1 <= t0) return 0f;
            float baseY = C.x;
            if (Mathf.Abs(P.y) > 1e-6f)
            {
                float tc = baseY / P.y;
                if (tc > t0 && tc < t1)
                    return DenseNoCrossing(t0, tc, P, length, B, C) + DenseNoCrossing(tc, t1, P, length, B, C);
            }
            return DenseNoCrossing(t0, t1, P, length, B, C);
        }

        static float DenseNoCrossing(float t0, float t1, Vector3 P, float length, Vector4 B, Vector4 C)
        {
            float span = (t1 - t0) * length;
            float y0 = t0 * P.y - C.x, y1 = t1 * P.y - C.x;
            if (0.5f * (y0 + y1) <= 0f) return span; // below the base: full density
            float k = B.w;
            float low = Mathf.Max(Mathf.Min(y0, y1), 0f);
            float e = k * low;
            if (e > 125f) return 0f;
            float x = k * Mathf.Abs(y1 - y0);
            float g = x < 1e-4f ? 1f - 0.5f * Ln2 * x : (1f - Mathf.Pow(2f, -Mathf.Min(x, 125f))) / (x * Ln2);
            return span * Mathf.Pow(2f, -e) * g;
        }

        static float Ramp(float t0, float t1, Vector3 P, float length, Vector4 A, Vector4 B, Vector4 C)
        {
            if (t1 <= t0) return 0f;
            float dt = (t1 - t0) / RampSamples, sum = 0f;
            for (int i = 0; i < RampSamples; i++)
            {
                float t = t0 + (i + 0.5f) * dt;
                Vector3 p = P * t;
                float outside = Mathf.Max(Mathf.Abs(p.x - A.x) - B.x, Mathf.Abs(p.z - A.z) - B.y);
                float ramp = Mathf.Clamp01(outside / A.w);
                float height = Mathf.Max(p.y - C.x, 0f);
                sum += ramp * Mathf.Pow(2f, -Mathf.Min(B.w * height, 125f));
            }
            return sum * dt * length;
        }
    }
}
