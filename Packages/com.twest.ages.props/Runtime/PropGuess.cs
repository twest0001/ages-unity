// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Props
{
    /// <summary>The tagger's guess for one object.</summary>
    public struct PropGuessResult
    {
        public PropMaterialKind material;
        public PropSizeClass sizeClass;
        public Vector3 size;
        public float mass;
        public bool fixedInPlace;
        public bool windLiftable;
        public bool breakable;
        /// <summary>True when a keyword matched; false when the material is only a default.</summary>
        public bool confident;
    }

    /// <summary>Sensible automatic guesses from an object's name, its material names and its size. Used by batch tagging.</summary>
    public static class PropGuess
    {
        struct Rule
        {
            public PropMaterialKind kind;
            public string[] words;
            public Rule(PropMaterialKind kind, params string[] words) { this.kind = kind; this.words = words; }
        }

        // Earlier rules win. Material names are tried before object names.
        static readonly Rule[] s_Rules =
        {
            new Rule(PropMaterialKind.Glass, "glass", "window", "bottle", "mirror", "pane"),
            new Rule(PropMaterialKind.Fabric, "fabric", "cloth", "tarp", "flag", "umbrella", "blanket", "curtain", "canvas", "banner", "tent", "awning", "sail"),
            new Rule(PropMaterialKind.Cardboard, "cardboard", "carton", "paper"),
            new Rule(PropMaterialKind.Ceramic, "ceramic", "porcelain", "vase", "flowerpot", "mug", "tile", "toilet"),
            new Rule(PropMaterialKind.Rubber, "rubber", "tire", "tyre", "hose", "mat"),
            new Rule(PropMaterialKind.Foliage, "leaf", "leaves", "bush", "plant", "hedge", "grass", "tree", "shrub", "foliage", "branch"),
            new Rule(PropMaterialKind.Concrete, "concrete", "cement", "curb", "kerb", "foundation", "pavement", "asphalt"),
            new Rule(PropMaterialKind.Stone, "stone", "rock", "brick", "boulder", "gravel", "marble"),
            new Rule(PropMaterialKind.Metal, "metal", "steel", "iron", "aluminium", "aluminum", "tin", "can", "pipe", "grill", "bbq", "ladder", "pole", "car", "truck", "chain", "gutter", "roofing"),
            new Rule(PropMaterialKind.Plastic, "plastic", "bin", "pool", "cone", "gnome", "flamingo", "cooler", "bucket", "tub", "toy", "pvc", "wheelie"),
            new Rule(PropMaterialKind.Wood, "wood", "plank", "board", "log", "fence", "crate", "pallet", "barrel", "table", "chair", "bench", "shed", "door", "deck", "stump", "beam"),
        };

        static readonly string[] s_Fixed = { "house", "building", "wall", "garage", "roof", "foundation", "chimney", "pole", "road", "curb", "kerb", "terrain", "ground", "tree", "trunk", "lamppost", "streetlight", "transformer", "hydrant" };
        static readonly string[] s_BreakWords = { "window", "board", "plank", "fence", "glass", "pane", "shed", "crate", "pallet", "branch", "sign" };

        static bool Has(string text, string word) => text.IndexOf(word, StringComparison.OrdinalIgnoreCase) >= 0;

        /// <summary>The material a name suggests, or false when nothing matched.</summary>
        public static bool TryMaterial(string name, out PropMaterialKind kind)
        {
            kind = PropMaterialKind.Wood;
            if (string.IsNullOrEmpty(name)) return false;
            foreach (var r in s_Rules)
                foreach (var w in r.words)
                    if (WordMatch(name, w)) { kind = r.kind; return true; }
            return false;
        }

        // Short words ("can", "car", "tin", "mat") match whole words only, so "scan" is not a can.
        static bool WordMatch(string text, string word)
        {
            if (word.Length > 4) return Has(text, word);
            int i = 0;
            while ((i = text.IndexOf(word, i, StringComparison.OrdinalIgnoreCase)) >= 0)
            {
                bool left = i == 0 || !char.IsLetter(text[i - 1]) || char.IsUpper(text[i]);
                int end = i + word.Length;
                bool right = end >= text.Length || !char.IsLetter(text[end]) || char.IsUpper(text[end]);
                if (left && right) return true;
                i = end;
            }
            return false;
        }

        /// <summary>Guesses everything for an object from its name, its material names and its measured size (zero: use the name only).</summary>
        public static PropGuessResult Guess(string objectName, string[] materialNames, Vector3 size)
        {
            var result = new PropGuessResult { material = PropMaterialKind.Wood };
            bool found = false;
            if (materialNames != null)
                foreach (var m in materialNames)
                    if (TryMaterial(m, out result.material)) { found = true; break; }
            if (!found) found = TryMaterial(objectName, out result.material);
            result.confident = found;

            bool hasSize = size.sqrMagnitude > 1e-6f;
            result.size = hasSize ? size : PropPresets.NominalSize(PropSizeClass.Medium);
            result.sizeClass = PropPresets.ClassOf(result.size);
            result.mass = PropPresets.EstimateMass(result.material, result.size);

            string name = objectName ?? "";
            foreach (var w in s_Fixed) if (WordMatch(name, w)) { result.fixedInPlace = true; break; }
            if (result.sizeClass == PropSizeClass.Huge) result.fixedInPlace = true;
            if (result.fixedInPlace) return result;

            var data = PropPresets.Material(result.material);
            result.windLiftable = result.mass < 60f && data.windCatch >= 0.5f;
            bool brittle = data.breakStrength <= 10f;
            bool wordBreak = false;
            foreach (var w in s_BreakWords) if (WordMatch(name, w)) { wordBreak = true; break; }
            result.breakable = wordBreak || (brittle && result.mass < 120f && result.material != PropMaterialKind.Plastic);
            return result;
        }
    }
}
