// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.UiFlow
{
    [Serializable]
    public class UiGlyph
    {
        public string key;
        [Tooltip("Gamepad family (empty = any).")]
        public string family;
        public Sprite sprite;
    }

    [Serializable]
    public class UiFamilyRule
    {
        [Tooltip("Gamepad product or layout name as the Input System reports it.")]
        public string hardwareName;
        public string family;
    }

    /// <summary>Button images per key and gamepad family.</summary>
    [CreateAssetMenu(menuName = "AGES/UI Flow/Glyph Set", fileName = "UiGlyphs")]
    public class UiGlyphSet : ScriptableObject
    {
        public List<UiGlyph> glyphs = new List<UiGlyph>();
        public List<UiFamilyRule> familyRules = new List<UiFamilyRule>();

        public static uint GlyphId(string key, string family) => AgesCore.NameId(key + "@" + (family ?? ""));

        public Sprite Find(uint glyphId)
        {
            foreach (var g in glyphs)
                if (GlyphId(g.key, g.family) == glyphId) return g.sprite;
            return null;
        }
    }
}
