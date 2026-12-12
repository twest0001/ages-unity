// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;

namespace Ages.Credits.EditorTools
{
    /// <summary>What a licence asks of a game that ships the asset.</summary>
    public sealed class LicenceInfo
    {
        public string Id;
        public string Name;
        public string Url;
        /// <summary>The author has to be named in the credits.</summary>
        public bool RequiresCredit;
        /// <summary>Not usable in a product that is sold or earns money.</summary>
        public bool NonCommercial;
        /// <summary>Shipping a modified copy is not allowed (converted and re-materialed assets are modified).</summary>
        public bool NoDerivatives;
        /// <summary>Changes must be shared under the same licence.</summary>
        public bool ShareAlike;
        /// <summary>False for "unknown": the tool cannot tell what is allowed.</summary>
        public bool Known = true;
        /// <summary>Two or three plain sentences saved as the licence text snapshot.</summary>
        public string Summary;
    }

    /// <summary>
    /// The licences AGES knows, a parser that turns the text sources print ("CC Attribution-NonCommercial",
    /// "cc-by-sa", a creativecommons.org link) into one id, and the facts about each id.
    /// </summary>
    public static class LicenceCatalog
    {
        public const string Unknown = "UNKNOWN";
        public const string Cc0 = "CC0-1.0";
        public const string Own = "OWN";
        public const string Custom = "CUSTOM";
        public const string UnityAssetStore = "UNITY-ASSET-STORE-EULA";
        public const string FabStandard = "FAB-STANDARD";
        public const string SketchfabStandard = "SKETCHFAB-STANDARD";
        public const string SketchfabEditorial = "SKETCHFAB-EDITORIAL";

        static readonly string[] s_ccIds =
        {
            "CC-BY-4.0", "CC-BY-SA-4.0", "CC-BY-ND-4.0", "CC-BY-NC-4.0", "CC-BY-NC-SA-4.0", "CC-BY-NC-ND-4.0",
        };

        static readonly List<LicenceInfo> s_other = new List<LicenceInfo>
        {
            new LicenceInfo { Id = Cc0, Name = "CC0 1.0 (public domain)", Url = "https://creativecommons.org/publicdomain/zero/1.0/",
                Summary = "The author gave up all rights. Use, change and ship it in any product with no credit required." },
            new LicenceInfo { Id = UnityAssetStore, Name = "Unity Asset Store EULA", Url = "https://unity.com/legal/as-terms",
                Summary = "Licensed through the Unity Asset Store. You may ship it inside your game; you may not resell or redistribute the asset on its own. No credit required unless the publisher asks." },
            new LicenceInfo { Id = FabStandard, Name = "Fab standard license", Url = "https://www.fab.com/eula",
                Summary = "Licensed through Fab. You may ship it inside your game; you may not resell or redistribute the asset on its own. Check the tier (personal or professional) on the listing against your studio." },
            new LicenceInfo { Id = SketchfabStandard, Name = "Sketchfab standard license", Url = "https://sketchfab.com/licenses",
                Summary = "Bought or licensed through the Sketchfab store. You may use it inside your product; you may not redistribute the file on its own." },
            new LicenceInfo { Id = SketchfabEditorial, Name = "Sketchfab editorial license", Url = "https://sketchfab.com/licenses", NonCommercial = true,
                Summary = "Editorial use only. Not allowed in a game that is sold." },
            new LicenceInfo { Id = "MIT", Name = "MIT", Url = "https://opensource.org/license/mit",
                Summary = "Free to use and change. The copyright notice must stay with copies." , RequiresCredit = true },
            new LicenceInfo { Id = "Apache-2.0", Name = "Apache 2.0", Url = "https://www.apache.org/licenses/LICENSE-2.0",
                Summary = "Free to use and change. Keep the license and notices with copies.", RequiresCredit = true },
            new LicenceInfo { Id = "OFL-1.1", Name = "SIL Open Font License 1.1", Url = "https://openfontlicense.org/",
                Summary = "Fonts may be used and shipped with a product. The font may not be sold on its own.", RequiresCredit = true },
            new LicenceInfo { Id = Own, Name = "Made by us", Url = "",
                Summary = "Created by the project's own team. No license needed." },
            new LicenceInfo { Id = Custom, Name = "Custom license (read the text)", Url = "",
                Summary = "A license AGES does not know. Save its text on the record and decide by hand.", Known = false },
            new LicenceInfo { Id = Unknown, Name = "Unknown", Url = "",
                Summary = "The license has not been recorded. Do not ship the asset until it is.", Known = false },
        };

        /// <summary>Every id the licence drop-down offers, most common first.</summary>
        public static IReadOnlyList<string> Ids { get; } =
            new[] { Cc0 }.Concat(s_ccIds).Concat(s_other.Select(o => o.Id).Where(i => i != Cc0)).ToArray();

        /// <summary>Facts about an id. Ids of the form CC-BY-... are read from their parts, any version.</summary>
        public static LicenceInfo Get(string id)
        {
            if (string.IsNullOrEmpty(id)) return Find(Unknown);
            var other = s_other.FirstOrDefault(o => string.Equals(o.Id, id, StringComparison.OrdinalIgnoreCase));
            if (other != null) return other;
            if (id.StartsWith("CC-BY", StringComparison.OrdinalIgnoreCase)) return FromCcId(id.ToUpperInvariant());
            return Find(Custom);
        }

        static LicenceInfo Find(string id) => s_other.First(o => o.Id == id);

        static LicenceInfo FromCcId(string id)
        {
            bool nc = id.Contains("-NC"), nd = id.Contains("-ND"), sa = id.Contains("-SA");
            string version = Regex.Match(id, @"\d\.\d").Value;
            if (version.Length == 0) version = "4.0";
            string kind = "by" + (nc ? "-nc" : "") + (nd ? "-nd" : "") + (sa ? "-sa" : "");
            string name = "Creative Commons Attribution" + (nc ? "-NonCommercial" : "") + (nd ? "-NoDerivatives" : "") +
                          (sa ? "-ShareAlike" : "") + " " + version;
            var parts = new List<string> { "The author must be named." };
            if (nc) parts.Add("Not for commercial use: not allowed in a game that is sold or earns money.");
            if (nd) parts.Add("No derivative works: a converted, re-textured or re-meshed copy may not be shipped.");
            if (sa) parts.Add("Changes must be shared under the same license.");
            if (!nc && !nd && !sa) parts.Add("Use, change and ship it in any product, commercial included.");
            return new LicenceInfo
            {
                Id = id, Name = name, Url = $"https://creativecommons.org/licenses/{kind}/{version}/",
                RequiresCredit = true, NonCommercial = nc, NoDerivatives = nd, ShareAlike = sa,
                Summary = string.Join(" ", parts),
            };
        }

        /// <summary>
        /// Turns whatever a source prints into a licence id: "CC Attribution", "cc-by-nc-sa-4.0",
        /// "https://creativecommons.org/licenses/by-sa/4.0/", "CC0 Public Domain", "Standard", "Unity Asset Store EULA".
        /// Empty text is UNKNOWN; text it cannot place is CUSTOM.
        /// </summary>
        public static string Parse(string text)
        {
            if (string.IsNullOrWhiteSpace(text)) return Unknown;
            string t = text.ToLowerInvariant();
            string flat = Regex.Replace(t, "[^a-z0-9.]+", " ").Trim();
            var tokens = new HashSet<string>(flat.Split(' '));
            if (t.Contains("cc0") || t.Contains("public domain") || t.Contains("publicdomain") || t.Contains("zero/1.0")) return Cc0;
            if (t.Trim() == Unknown.ToLowerInvariant()) return Unknown;
            if (t.Contains("asset store")) return UnityAssetStore;
            if (t.Contains("editorial")) return SketchfabEditorial;
            if (tokens.Contains("fab") || t.Contains("megascans")) return FabStandard;
            if (t.Contains("sketchfab") && t.Contains("standard")) return SketchfabStandard;

            bool cc = t.Contains("creativecommons") || t.Contains("creative commons") || tokens.Contains("cc") || t.Contains("attribution") ||
                      tokens.Contains("by") && (tokens.Contains("nc") || tokens.Contains("sa") || tokens.Contains("nd") || tokens.Contains("4.0") || tokens.Contains("3.0") || tokens.Contains("2.0"));
            if (cc)
            {
                bool nc = t.Contains("noncommercial") || t.Contains("non-commercial") || tokens.Contains("nc");
                bool nd = t.Contains("noderiv") || t.Contains("no-deriv") || tokens.Contains("nd");
                bool sa = t.Contains("sharealike") || t.Contains("share-alike") || tokens.Contains("sa");
                string version = tokens.Contains("3.0") ? "3.0" : tokens.Contains("2.0") ? "2.0" : "4.0";
                var m = Regex.Match(t, @"licenses/by[a-z-]*/(\d\.\d)");
                if (m.Success) version = m.Groups[1].Value;
                return "CC-BY" + (nc ? "-NC" : "") + (nd ? "-ND" : "") + (sa ? "-SA" : "") + "-" + version;
            }
            if (tokens.Contains("mit")) return "MIT";
            if (tokens.Contains("apache")) return "Apache-2.0";
            if (tokens.Contains("ofl") || t.Contains("open font")) return "OFL-1.1";
            if (t.Contains("made by us") || t.Contains("own work") || tokens.Contains("own") || t.Contains("original")) return Own;
            if (tokens.Contains("standard")) return SketchfabStandard;
            return Custom;
        }

        /// <summary>The text saved on a record when it has none: what the licence means, its link, and when it was captured.</summary>
        public static string Snapshot(string id, DateTime utc)
        {
            var info = Get(id);
            return $"{info.Name} ({info.Id})\n{info.Summary}" + (string.IsNullOrEmpty(info.Url) ? "" : $"\nFull text: {info.Url}") +
                   $"\nCaptured {utc:yyyy-MM-dd} by AGES Credits from the id on the record. Check the source page if it matters.";
        }
    }
}
