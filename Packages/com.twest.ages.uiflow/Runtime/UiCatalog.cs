// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;

namespace Ages.UiFlow
{
    /// <summary>Cooks an action set and a glyph set into the catalog blob of ages_uiflow.h.</summary>
    public static class UiCatalog
    {
        public static byte[] Cook(UiActionSet actions, UiGlyphSet glyphs)
        {
            var sorted = new SortedDictionary<uint, UiAction>();
            if (actions != null)
                foreach (var a in actions.actions)
                {
                    uint id = UiKeys.Id(a.name);
                    if (id != 0) sorted[id] = a; // the editor validator reports duplicates
                }

            var glyphList = new List<UiGlyph>();
            if (glyphs != null)
                foreach (var g in glyphs.glyphs)
                    if (!string.IsNullOrEmpty(g.key)) glyphList.Add(g);
            var rules = new List<UiFamilyRule>();
            if (glyphs != null)
                foreach (var r in glyphs.familyRules)
                    if (!string.IsNullOrEmpty(r.hardwareName) && !string.IsNullOrEmpty(r.family)) rules.Add(r);

            uint keyCount = 0;
            foreach (var a in sorted.Values)
                foreach (var k in a.keys)
                    if (!string.IsNullOrEmpty(k.key)) keyCount++;

            uint total = 32u + 24u * (uint)sorted.Count + 24u * keyCount + 16u * (uint)glyphList.Count + 8u * (uint)rules.Count;
            using (var stream = new MemoryStream((int)total))
            using (var w = new BinaryWriter(stream))
            {
                w.Write(AgesUiflowH.AGES_UIFLOW_CATALOG_MAGIC);
                w.Write(AgesUiflowH.AGES_UIFLOW_CATALOG_VERSION);
                w.Write(32u);
                w.Write(total);
                w.Write((uint)sorted.Count);
                w.Write(keyCount);
                w.Write((uint)glyphList.Count);
                w.Write((uint)rules.Count);

                uint begin = 0;
                foreach (var pair in sorted)
                {
                    uint count = 0;
                    foreach (var k in pair.Value.keys)
                        if (!string.IsNullOrEmpty(k.key)) count++;
                    w.Write(pair.Key);
                    w.Write(UiKeys.Id(pair.Value.displayName));
                    w.Write(pair.Value.navPriority);
                    w.Write(pair.Value.isBack ? AgesUiflowH.AGES_UIFLOW_ACTION_BACK : 0u);
                    w.Write(begin);
                    w.Write(count);
                    begin += count;
                }
                foreach (var a in sorted.Values)
                    foreach (var k in a.keys)
                    {
                        if (string.IsNullOrEmpty(k.key)) continue;
                        w.Write(UiKeys.Id(k.key));
                        w.Write((int)k.inputType);
                        w.Write(UiKeys.Id(k.family));
                        w.Write(k.holdTime);
                        w.Write(k.rollbackTime);
                        w.Write(0u);
                    }
                foreach (var g in glyphList)
                {
                    w.Write(UiKeys.Id(g.key));
                    w.Write(UiKeys.Id(g.family));
                    w.Write(UiGlyphSet.GlyphId(g.key, g.family));
                    w.Write(0u);
                }
                foreach (var r in rules)
                {
                    w.Write(UiKeys.Id(r.hardwareName));
                    w.Write(UiKeys.Id(r.family));
                }
                w.Flush();
                return stream.ToArray();
            }
        }
    }
}
