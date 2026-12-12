// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>
    /// AnimationCurve -> unweighted Hermite keys. Unweighted segments copy over as they
    /// are; weighted ones are split until they match within <see cref="Tolerance"/>.
    /// </summary>
    public static class CurveKeys
    {
        public const float Tolerance = 1e-4f;

        public static List<AgesAbCurveKey> Cook(AnimationCurve curve)
        {
            var keys = curve.keys;
            var result = new List<AgesAbCurveKey>(keys.Length);
            for (int i = 0; i < keys.Length; i++)
            {
                var k = keys[i];
                if (i > 0 && !(k.time > keys[i - 1].time)) throw new InvalidOperationException("curve key times must increase");
                result.Add(new AgesAbCurveKey { time = k.time, value = k.value, in_tangent = k.inTangent, out_tangent = k.outTangent });
            }
            // From the back, so inserting keys does not move the segments still to do.
            for (int i = keys.Length - 2; i >= 0; i--)
            {
                bool weighted = (keys[i].weightedMode & WeightedMode.Out) != 0 || (keys[i + 1].weightedMode & WeightedMode.In) != 0;
                if (!weighted || float.IsInfinity(keys[i].outTangent) || float.IsInfinity(keys[i + 1].inTangent)) continue;
                var middle = new List<AgesAbCurveKey>();
                float a = result[i].time, b = result[i + 1].time;
                var first = result[i];
                var last = result[i + 1];
                first.out_tangent = Slope(curve, a, b, a);
                last.in_tangent = Slope(curve, a, b, b);
                Split(curve, a, b, first, last, middle, 0);
                result[i] = first;
                result[i + 1] = last;
                result.InsertRange(i + 1, middle);
            }
            return result;
        }

        static float Slope(AnimationCurve c, float a, float b, float t)
        {
            float h = (b - a) * 1e-3f;
            float lo = Mathf.Max(a, t - h), hi = Mathf.Min(b, t + h);
            return (c.Evaluate(hi) - c.Evaluate(lo)) / (hi - lo);
        }

        static void Split(AnimationCurve c, float a, float b, AgesAbCurveKey ka, AgesAbCurveKey kb, List<AgesAbCurveKey> into, int depth)
        {
            float worst = 0;
            for (int i = 1; i < 16; i++)
            {
                float t = Mathf.Lerp(a, b, i / 16f);
                worst = Mathf.Max(worst, Mathf.Abs(Hermite(ka, kb, t) - c.Evaluate(t)));
            }
            if (worst <= Tolerance * 0.5f || depth >= 10) return;
            float m = 0.5f * (a + b);
            float slope = Slope(c, a, b, m);
            var km = new AgesAbCurveKey { time = m, value = c.Evaluate(m), in_tangent = slope, out_tangent = slope };
            Split(c, a, m, ka, km, into, depth + 1);
            into.Add(km);
            Split(c, m, b, km, kb, into, depth + 1);
        }

        /// <summary>The library's segment formula (curves.cpp).</summary>
        public static float Hermite(AgesAbCurveKey a, AgesAbCurveKey b, float x)
        {
            if (float.IsInfinity(a.out_tangent) || float.IsInfinity(b.in_tangent)) return a.value;
            float dt = (float)(b.time - a.time);
            float t = (float)((float)(x - a.time) / dt);
            float t2 = (float)(t * t), t3 = (float)(t2 * t);
            float m0 = (float)(a.out_tangent * dt), m1 = (float)(b.in_tangent * dt);
            return (float)((float)((float)((float)(2f * t3 - 3f * t2 + 1f) * a.value + (float)(t3 - 2f * t2 + t) * m0)
                           + (float)(t3 - t2) * m1) + (float)(-2f * t3 + 3f * t2) * b.value);
        }

        public static float Evaluate(IReadOnlyList<AgesAbCurveKey> k, float x)
        {
            if (k.Count == 0) return 0;
            if (!(x > k[0].time)) return k[0].value;
            if (x >= k[k.Count - 1].time) return k[k.Count - 1].value;
            int lo = 0, hi = k.Count - 1;
            while (hi - lo > 1)
            {
                int mid = lo + (hi - lo) / 2;
                if (k[mid].time <= x) lo = mid;
                else hi = mid;
            }
            return Hermite(k[lo], k[hi], x);
        }
    }
}
