// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>The kinds of thing the setup tells apart. Stored on the prefab as a Unity tag and on <see cref="AgesAssetInfo"/>.</summary>
    public static class SetupRules
    {
        static readonly string[] s_vehicle = { "car", "truck", "van", "bus", "vehicle", "pickup", "tractor", "bicycle", "bike", "boat", "trailer", "jeep", "lorry", "ambulance", "sedan", "suv", "motorcycle", "excavator", "forklift" };
        static readonly string[] s_character = { "character", "person", "human", "man", "woman", "boy", "girl", "zombie", "npc", "mannequin", "dummy", "soldier", "worker", "child", "avatar", "robot" };
        static readonly string[] s_tool = { "tool", "hammer", "wrench", "saw", "axe", "shovel", "drill", "flashlight", "chainsaw", "crowbar", "screwdriver", "pliers", "radio", "mallet", "pickaxe", "spade", "rake", "broom", "torch", "extinguisher", "hose" };
        static readonly string[] s_environment = { "tree", "rock", "boulder", "building", "house", "wall", "fence", "terrain", "grass", "bush", "plant", "cliff", "road", "street", "pole", "roof", "shed", "barn", "bridge", "tower", "stump", "log", "cabin", "garage", "hill", "mountain", "foliage", "hedge" };

        public static string[] Tokens(IEnumerable<string> texts)
        {
            var set = new HashSet<string>();
            foreach (string t in texts)
            {
                if (string.IsNullOrEmpty(t)) continue;
                string spaced = Regex.Replace(t, "([a-z])([A-Z])", "$1 $2").ToLowerInvariant();
                foreach (string w in Regex.Split(spaced, "[^a-z0-9]+"))
                {
                    if (w.Length == 0) continue;
                    set.Add(w);
                    if (w.Length > 3 && w.EndsWith("s")) set.Add(w.Substring(0, w.Length - 1));
                }
            }
            return set.ToArray();
        }

        /// <summary>Category from names, tags and size. Vehicle, character, tool and environment words win in that order; otherwise big things are environment and the rest props.</summary>
        public static AssetCategory Categorize(IEnumerable<string> words, Vector3 sizeMeters)
        {
            var tokens = new HashSet<string>(Tokens(words));
            bool Any(string[] list) => list.Any(tokens.Contains);
            if (Any(s_vehicle)) return AssetCategory.Vehicle;
            if (Any(s_character)) return AssetCategory.Character;
            if (Any(s_tool) && Mathf.Max(sizeMeters.x, sizeMeters.y, sizeMeters.z) < 2.5f) return AssetCategory.Tool;
            if (Any(s_environment)) return AssetCategory.Environment;
            return Mathf.Max(sizeMeters.x, sizeMeters.y, sizeMeters.z) > 6f ? AssetCategory.Environment : AssetCategory.Prop;
        }

        /// <summary>Plausible largest dimension, in metres, for each category: used to catch a model exported in centimetres or inches.</summary>
        public static (float min, float max) SizeRange(AssetCategory c)
        {
            switch (c)
            {
                case AssetCategory.Tool: return (0.08f, 1.8f);
                case AssetCategory.Character: return (1.2f, 2.4f);
                case AssetCategory.Vehicle: return (1.5f, 14f);
                case AssetCategory.Environment: return (0.4f, 80f);
                default: return (0.03f, 4.5f);
            }
        }

        public struct ScaleResult
        {
            public float Factor;
            /// <summary>False when no tried factor gave a plausible size: the model was left as it came.</summary>
            public bool Plausible;
            public string Note;
        }

        /// <summary>
        /// How much to scale a model that measures <paramref name="measured"/> (largest side, importer units taken as metres).
        /// A stated real size wins. Otherwise the powers of ten that exporters mix up (mm, cm, inches, km) are tried.
        /// </summary>
        public static ScaleResult FitScale(float measuredMax, float statedMax, AssetCategory category)
        {
            if (measuredMax <= 1e-6f) return new ScaleResult { Factor = 1f, Plausible = false, Note = "The model has no size." };
            if (statedMax > 1e-4f)
            {
                float f = statedMax / measuredMax;
                if (Mathf.Abs(f - 1f) < 0.02f) return new ScaleResult { Factor = 1f, Plausible = true, Note = "Size already matches the source's real size." };
                return new ScaleResult { Factor = f, Plausible = true, Note = $"Scaled ×{f:0.####} to the source's real size ({statedMax:0.##} m)." };
            }
            var (min, max) = SizeRange(category);
            if (measuredMax >= min && measuredMax <= max) return new ScaleResult { Factor = 1f, Plausible = true, Note = "Size looks right." };
            float centre = Mathf.Sqrt(min * max);
            float bestF = 1f, bestScore = float.MaxValue;
            foreach (float f in new[] { 0.01f, 0.1f, 0.0254f, 0.001f, 10f, 100f, 1000f, 39.37f })
            {
                float size = measuredMax * f;
                if (size < min || size > max) continue;
                float score = Mathf.Abs(Mathf.Log(size / centre));
                if (score < bestScore) { bestScore = score; bestF = f; }
            }
            if (bestScore == float.MaxValue)
                return new ScaleResult { Factor = 1f, Plausible = false, Note = $"Size {measuredMax:0.###} m looks wrong for a {category} but no unit fix fits. Left as it is." };
            return new ScaleResult { Factor = bestF, Plausible = true, Note = $"Scaled ×{bestF:0.####}: {measuredMax:0.###} m was not plausible for a {category}." };
        }

        static readonly (string[] words, float density, float hollow, string name)[] s_materials =
        {
            (new[] { "metal", "steel", "iron", "tin", "chrome", "brass", "copper" }, 7800f, 0.12f, "metal"),
            (new[] { "aluminium", "aluminum" }, 2700f, 0.12f, "aluminium"),
            (new[] { "wood", "wooden", "plank", "planks", "timber", "pallet", "crate", "barrel", "log" }, 600f, 0.55f, "wood"),
            (new[] { "plastic", "pvc", "bucket" }, 950f, 0.15f, "plastic"),
            (new[] { "rubber", "tire", "tyre" }, 1100f, 0.4f, "rubber"),
            (new[] { "concrete", "cement", "brick", "bricks", "block" }, 2300f, 0.9f, "concrete"),
            (new[] { "stone", "rock", "boulder", "granite", "marble" }, 2600f, 1f, "stone"),
            (new[] { "glass" }, 2500f, 0.1f, "glass"),
            (new[] { "fabric", "cloth", "tarp", "canvas", "cotton", "flag", "banner", "sack", "cushion", "pillow" }, 300f, 0.5f, "fabric"),
            (new[] { "rope", "cable", "wire" }, 700f, 0.5f, "rope"),
            (new[] { "paper", "cardboard", "carton" }, 250f, 0.2f, "paper"),
            (new[] { "foliage", "leaf", "leaves", "plant", "bush", "grass", "tree" }, 350f, 0.5f, "foliage"),
            (new[] { "ceramic", "pottery", "clay", "pot", "vase" }, 2000f, 0.3f, "ceramic"),
        };

        public struct MassResult
        {
            public float Kg;
            public string Material;
            public string Note;
        }

        /// <summary>
        /// Mass from size and material. <paramref name="closedVolume"/> is the enclosed volume in m³ of a closed mesh (zero when the mesh
        /// is open); an open mesh uses a fraction of the bounding box that depends on the material. The result is clamped to a sensible range.
        /// </summary>
        public static MassResult EstimateMass(float closedVolume, Vector3 sizeMeters, IEnumerable<string> words, AssetCategory category)
        {
            float box = Mathf.Max(sizeMeters.x * sizeMeters.y * sizeMeters.z, 1e-6f);
            var tokens = new HashSet<string>(Tokens(words));
            float density = 800f, hollow = 0.4f;
            string material = "generic";
            foreach (var m in s_materials)
                if (m.words.Any(tokens.Contains)) { density = m.density; hollow = m.hollow; material = m.name; break; }

            if (category == AssetCategory.Vehicle)
                return new MassResult { Kg = Mathf.Clamp(box * 160f, 150f, 20000f), Material = "vehicle", Note = "Vehicle: 160 kg per m³ of its box." };
            if (category == AssetCategory.Character)
                return new MassResult { Kg = 75f, Material = "person", Note = "Character: 75 kg." };

            bool closed = closedVolume > box * 0.02f && closedVolume <= box * 1.05f;
            float volume = closed ? closedVolume : box * hollow * 0.6f;
            float kg = volume * density;
            var (lo, hi) = category == AssetCategory.Tool ? (0.05f, 30f) : (0.1f, 2500f);
            return new MassResult
            {
                Kg = Mathf.Clamp(kg, lo, hi), Material = material,
                Note = $"{(closed ? "Closed mesh" : "Open mesh, estimated")} volume {volume:0.####} m³ × {density:0} kg/m³ ({material}).",
            };
        }

        /// <summary>Names that should get two-sided rendering: thin, flat or see-through things.</summary>
        public static bool WantsTwoSided(IEnumerable<string> words)
        {
            var tokens = new HashSet<string>(Tokens(words));
            return new[] { "leaf", "leaves", "foliage", "plant", "grass", "bush", "fern", "hedge", "cloth", "fabric", "tarp", "flag", "banner", "curtain", "canvas", "sheet", "cape", "sail", "tent", "hair", "petal", "branch", "vine", "ivy", "weed", "palm" }
                .Any(tokens.Contains);
        }
    }
}
