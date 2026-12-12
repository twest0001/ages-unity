// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>
    /// Gradients and curves as text, because Graph Toolkit ports cannot hold them. A gradient is
    /// "position:#RRGGBB" or "position:#RRGGBBAA" stops (sRGB, positions 0 to 1); a curve is
    /// "time,value" keys. Stops are separated by spaces.
    /// </summary>
    internal static class ValueText
    {
        public const string DefaultGradient = "0:#000000 1:#FFFFFF";
        public const string DefaultCurve = "0,0 1,1";

        static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

        public static string Format(Gradient gradient)
        {
            var times = new SortedSet<float>();
            foreach (var k in gradient.colorKeys) times.Add(k.time);
            foreach (var k in gradient.alphaKeys) times.Add(k.time);
            var text = new StringBuilder();
            foreach (float t in times)
            {
                if (text.Length > 0) text.Append(' ');
                var c = gradient.Evaluate(t);
                text.Append(t.ToString("0.###", Inv)).Append(':').Append('#').Append(ColorUtility.ToHtmlStringRGBA(c));
            }
            return text.ToString();
        }

        public static bool TryParseGradient(string text, out Gradient gradient, out string error)
        {
            gradient = null;
            error = null;
            var colors = new List<GradientColorKey>();
            var alphas = new List<GradientAlphaKey>();
            foreach (var token in Split(text))
            {
                int colon = token.IndexOf(':');
                if (colon <= 0 || !float.TryParse(token.Substring(0, colon), NumberStyles.Float, Inv, out float time) ||
                    time < 0f || time > 1f || !ColorUtility.TryParseHtmlString(token.Substring(colon + 1), out var color))
                {
                    error = $"'{token}' is not a gradient stop; write position:#RRGGBB with the position from 0 to 1.";
                    return false;
                }
                colors.Add(new GradientColorKey(color, time));
                alphas.Add(new GradientAlphaKey(color.a, time));
            }
            if (colors.Count == 0 || colors.Count > 8)
            {
                error = colors.Count == 0 ? "The gradient needs at least one stop." : "A gradient has at most 8 stops.";
                return false;
            }
            colors.Sort((a, b) => a.time.CompareTo(b.time));
            alphas.Sort((a, b) => a.time.CompareTo(b.time));
            gradient = new Gradient();
            gradient.SetKeys(colors.ToArray(), alphas.ToArray());
            return true;
        }

        public static string Format(AnimationCurve curve) =>
            string.Join(" ", curve.keys.Select(k => k.time.ToString("0.###", Inv) + "," + k.value.ToString("0.###", Inv)));

        public static bool TryParseCurve(string text, out AnimationCurve curve, out string error)
        {
            curve = null;
            error = null;
            var points = new List<Vector2>();
            foreach (var token in Split(text))
            {
                var parts = token.Split(',');
                if (parts.Length != 2 || !float.TryParse(parts[0], NumberStyles.Float, Inv, out float t) ||
                    !float.TryParse(parts[1], NumberStyles.Float, Inv, out float v))
                {
                    error = $"'{token}' is not a curve key; write time,value.";
                    return false;
                }
                points.Add(new Vector2(t, v));
            }
            if (points.Count == 0 || points.Count > 16)
            {
                error = points.Count == 0 ? "The curve needs at least one key." : "A curve has at most 16 keys.";
                return false;
            }
            points.Sort((a, b) => a.x.CompareTo(b.x));
            for (int i = 1; i < points.Count; i++)
                if (points[i].x <= points[i - 1].x)
                {
                    error = "Curve keys need different times.";
                    return false;
                }
            // Smooth tangents: the slope between the neighbours.
            var keys = new Keyframe[points.Count];
            for (int i = 0; i < points.Count; i++)
            {
                var before = points[Math.Max(i - 1, 0)];
                var after = points[Math.Min(i + 1, points.Count - 1)];
                float slope = after.x > before.x ? (after.y - before.y) / (after.x - before.x) : 0f;
                keys[i] = new Keyframe(points[i].x, points[i].y, slope, slope);
            }
            curve = new AnimationCurve(keys);
            return true;
        }

        static IEnumerable<string> Split(string text) =>
            (text ?? "").Split(new[] { ' ', '\t', '\n', ';' }, StringSplitOptions.RemoveEmptyEntries);
    }
}
