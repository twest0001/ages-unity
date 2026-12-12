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

        /// <summary>What the file says about its own unit, as a factor that turns its numbers into meters (0.01 for centimeters). Factor 1 with a text means "meters, or already converted".</summary>
        public struct UnitHint
        {
            public float Factor;
            public string Text;
            public bool Has => Factor > 0f && Text != null;
        }

        /// <summary>Two-word names checked before single words: "street lamp" is not a lamp, "electricity poles" are tall.</summary>
        static readonly (string phrase, float min, float max)[] s_namePhrases =
        {
            ("street lamp", 2.5f, 14f), ("street light", 2.5f, 14f), ("lamp post", 2.5f, 14f), ("light post", 2.5f, 14f), ("light pole", 2.5f, 20f),
            ("utility pole", 4f, 25f), ("electricity pole", 4f, 25f), ("electric pole", 4f, 25f), ("power pole", 4f, 25f),
            ("telegraph pole", 4f, 25f), ("telephone pole", 4f, 25f), ("flag pole", 3f, 20f), ("traffic light", 2f, 8f),
            ("road sign", 0.4f, 5f), ("street sign", 0.4f, 5f), ("floor lamp", 1f, 2.2f), ("desk lamp", 0.2f, 0.9f), ("table lamp", 0.2f, 1f),
        };

        /// <summary>
        /// Typical largest dimension, in meters, of everyday things by name. Matched on the asset's own name only, never on tags (a chair is
        /// often tagged "house"). <c>indoor</c> entries are skipped for environment and vehicle assets: a "lamp" outdoors is a street lamp.
        /// </summary>
        static readonly (string[] words, float min, float max, bool indoor)[] s_nameSizes =
        {
            (new[] { "streetlight", "streetlamp", "lamppost", "lightpole" }, 2.5f, 14f, false), (new[] { "flagpole" }, 3f, 20f, false),
            (new[] { "pole" }, 1.5f, 25f, false),
            (new[] { "lantern" }, 0.15f, 0.8f, false), (new[] { "lamp" }, 0.2f, 2.5f, true),
            (new[] { "chair", "armchair" }, 0.5f, 1.4f, false), (new[] { "stool" }, 0.3f, 0.9f, false), (new[] { "table" }, 0.5f, 3f, false), (new[] { "desk" }, 0.8f, 2.2f, false),
            (new[] { "sofa", "couch" }, 1.2f, 2.8f, false), (new[] { "bed" }, 1.6f, 2.4f, false), (new[] { "bench" }, 1f, 2.5f, false),
            (new[] { "shelf", "bookcase", "cabinet", "wardrobe", "cupboard" }, 0.5f, 2.5f, false),
            (new[] { "door" }, 1.6f, 2.8f, false), (new[] { "window" }, 0.4f, 2.5f, false), (new[] { "ladder" }, 1f, 6f, false),
            (new[] { "barrel" }, 0.5f, 1.4f, false), (new[] { "crate" }, 0.2f, 1.6f, false), (new[] { "bucket" }, 0.2f, 0.6f, false), (new[] { "bottle" }, 0.08f, 0.4f, false),
            (new[] { "cup", "mug" }, 0.06f, 0.2f, false), (new[] { "sandbag" }, 0.3f, 0.8f, false), (new[] { "generator" }, 0.4f, 1.5f, false),
            (new[] { "hydrant" }, 0.5f, 1.2f, false), (new[] { "mailbox" }, 0.3f, 1.8f, false), (new[] { "sign" }, 0.3f, 3.5f, false),
            (new[] { "hammer", "mallet" }, 0.2f, 0.6f, false), (new[] { "wrench" }, 0.15f, 0.7f, false), (new[] { "axe" }, 0.5f, 1f, false), (new[] { "chainsaw" }, 0.3f, 0.9f, false),
            (new[] { "shovel", "spade", "rake", "broom" }, 0.9f, 2f, false), (new[] { "flashlight" }, 0.1f, 0.4f, false), (new[] { "radio" }, 0.1f, 0.6f, false),
            (new[] { "bicycle", "bike" }, 1.4f, 2.1f, false), (new[] { "motorcycle" }, 1.7f, 2.5f, false), (new[] { "car", "sedan", "suv", "pickup", "jeep", "ambulance" }, 3f, 6.2f, false),
            (new[] { "van" }, 4f, 7f, false), (new[] { "truck", "lorry" }, 4f, 12f, false), (new[] { "bus" }, 7f, 15f, false),
            (new[] { "tree" }, 2f, 45f, false), (new[] { "bush", "shrub" }, 0.4f, 4f, false), (new[] { "house", "cabin" }, 4f, 30f, false), (new[] { "barn" }, 8f, 40f, false),
            (new[] { "shed", "garage" }, 2f, 9f, false), (new[] { "building" }, 6f, 150f, false),
            (new[] { "person", "man", "woman", "character", "human" }, 1.4f, 2.1f, false), (new[] { "dog" }, 0.4f, 1.2f, false),
        };

        // The words of each name in order, lower case, a plural "s" dropped ("Modular_ElectricityPoles" -> modular electricity pole).
        static IEnumerable<string[]> WordRuns(IEnumerable<string> texts)
        {
            foreach (string t in texts)
            {
                if (string.IsNullOrEmpty(t)) continue;
                string spaced = Regex.Replace(t, "([a-z])([A-Z])", "$1 $2").ToLowerInvariant();
                yield return Regex.Split(spaced, "[^a-z]+").Where(w => w.Length > 0)
                    .Select(w => w.Length > 3 && w.EndsWith("s") && !w.EndsWith("ss") ? w.Substring(0, w.Length - 1) : w).ToArray();
            }
        }

        /// <summary>
        /// The plausible largest dimension for the asset's name, or null: a two-word name first ("street lamp"), then the first table entry
        /// any name word matches. With a <paramref name="category"/>, indoor things (a lamp) are not matched for environment and vehicle assets.
        /// </summary>
        public static (float min, float max, string word)? NameSizeRange(IEnumerable<string> nameWords, AssetCategory? category = null)
        {
            if (nameWords == null) return null;
            var list = nameWords.ToList();
            foreach (var run in WordRuns(list))
                for (int i = 0; i + 1 < run.Length; i++)
                {
                    string pair = run[i] + " " + run[i + 1];
                    foreach (var p in s_namePhrases)
                        if (p.phrase == pair) return (p.min, p.max, p.phrase);
                }
            bool outdoor = category == AssetCategory.Environment || category == AssetCategory.Vehicle;
            var tokens = new HashSet<string>(Tokens(list));
            foreach (var e in s_nameSizes)
            {
                if (e.indoor && outdoor) continue;
                foreach (string w in e.words)
                    if (tokens.Contains(w)) return (e.min, e.max, w);
            }
            return null;
        }

        /// <summary>
        /// The scale that makes a model real-world size. In order: the size the source states; the size the name implies (a lantern, a chair, a
        /// car) or the category's range; powers of ten (and inches) when the measured size is clearly outside it, preferring the factor the
        /// file's own unit hint gives. A model whose size is already plausible is left alone.
        /// </summary>
        public static ScaleResult FitScale(float measuredMax, float statedMax, AssetCategory category, IEnumerable<string> nameWords = null, UnitHint hint = default)
        {
            if (measuredMax <= 1e-6f) return new ScaleResult { Factor = 1f, Plausible = false, Note = "The model has no size." };
            if (statedMax > 1e-4f)
            {
                float f = statedMax / measuredMax;
                if (Mathf.Abs(f - 1f) < 0.02f) return new ScaleResult { Factor = 1f, Plausible = true, Note = "Size already matches the source's real size." };
                return new ScaleResult { Factor = f, Plausible = true, Note = $"Scaled ×{f:0.####} to the source's real size ({statedMax:0.##} m)." };
            }

            var named = NameSizeRange(nameWords, category);
            float min, max; string what; bool strict;
            if (named != null) { min = named.Value.min; max = named.Value.max; what = $"a {named.Value.word} ({named.Value.min:0.##} to {named.Value.max:0.##} m)"; strict = false; }
            else { (min, max) = SizeRange(category); what = $"a {category} ({min:0.##} to {max:0.##} m)"; strict = true; }

            // Name ranges give some slack (a big chair, a small car); only a clear miss is corrected.
            float lo = strict ? min : min / 1.5f, hi = strict ? max : max * 1.5f;
            string unit = hint.Has ? " The file says: " + hint.Text + "." : "";
            if (measuredMax >= lo && measuredMax <= hi)
                return new ScaleResult { Factor = 1f, Plausible = true, Note = "Size looks right." + (hint.Has && Mathf.Abs(hint.Factor - 1f) > 1e-4f ? unit + " It is already in meters." : "") };

            float centre = Mathf.Sqrt(min * max);
            if (hint.Has && Mathf.Abs(hint.Factor - 1f) > 1e-4f)
            {
                float size = measuredMax * hint.Factor;
                if (size >= min && size <= max)
                    return new ScaleResult { Factor = hint.Factor, Plausible = true, Note = $"Scaled ×{hint.Factor:0.####}: {measuredMax:0.###} m is not plausible for {what}, and the file says: {hint.Text}." };
            }
            float bestF = 1f, bestScore = float.MaxValue;
            foreach (float f in new[] { 0.01f, 0.1f, 0.0254f, 0.001f, 10f, 100f, 1000f, 39.37f })
            {
                float size = measuredMax * f;
                if (size < min || size > max) continue;
                float score = Mathf.Abs(Mathf.Log(size / centre)) + (f == 0.0254f || f == 39.37f ? 0.4f : 0f); // inches are rarer than centimeters
                if (score < bestScore) { bestScore = score; bestF = f; }
            }
            if (bestScore == float.MaxValue)
                return new ScaleResult { Factor = 1f, Plausible = false, Note = $"Size {measuredMax:0.###} m looks wrong for {what} but no unit fix fits. Left as it is." + unit };
            return new ScaleResult { Factor = bestF, Plausible = true, Note = $"Scaled ×{bestF:0.####}: {measuredMax:0.###} m is not plausible for {what}; {measuredMax * bestF:0.###} m is." + unit };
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
