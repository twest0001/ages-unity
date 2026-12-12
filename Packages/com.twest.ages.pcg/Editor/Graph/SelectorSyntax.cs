// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;

namespace Ages.Pcg.Editor
{
    /// <summary>
    /// The attribute selector grammar of docs/systems/pcg/DESIGN.md section 4.4, checked
    /// while the user types. The library parses selectors again when it loads a graph.
    /// </summary>
    internal static class SelectorSyntax
    {
        public static readonly string[] Properties =
        {
            "$Density", "$Position", "$Rotation", "$Scale", "$Transform", "$Color", "$Seed", "$Steepness",
            "$BoundsMin", "$BoundsMax", "$Extents", "$LocalCenter", "$LocalSize", "$ScaledLocalSize", "$Index",
        };

        static readonly string[] s_Extractors =
        {
            "X", "Y", "Z", "W", "R", "G", "B", "A", "Length", "SquaredLength", "Normalized", "Sum", "Min", "Max",
            "Forward", "Right", "Up", "Pitch", "Yaw", "Roll", "Position", "Rotation", "Scale",
        };

        /// <summary>Null when the text is a valid selector (or empty: the node's default).</summary>
        public static string Error(string text)
        {
            if (string.IsNullOrEmpty(text)) return null;
            var parts = text.Split('.');
            int at = 0;
            if (parts[0].StartsWith("@", StringComparison.Ordinal) && parts[0] != "@Last" && parts[0] != "@Source")
            {
                if (parts[0] != "@Data" && parts[0] != "@Elements" && parts[0] != "@Points")
                    return $"unknown domain '{parts[0]}' (use @Data, @Elements or @Points)";
                at = 1;
            }
            if (at >= parts.Length || parts[at].Length == 0) return "missing attribute name";
            var name = parts[at];
            if (name[0] == '$' && Array.IndexOf(Properties, name) < 0) return $"unknown point property '{name}'";
            if (name[0] == '@' && name != "@Last" && name != "@Source") return $"unknown name '{name}'";
            int extractors = parts.Length - at - 1;
            if (extractors > 4) return "at most 4 extractors";
            for (int i = at + 1; i < parts.Length; i++)
                if (Array.IndexOf(s_Extractors, parts[i]) < 0) return $"unknown extractor '{parts[i]}'";
            return null;
        }
    }
}
