// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.UiFlow
{
    [Serializable]
    public class UiGlyph
    {
        [Tooltip("Canonical key name this image is for, such as kb/escape or pad/east.")]
        public string key;
        [Tooltip("Gamepad family (empty = any).")]
        public string family;
        [Tooltip("Image shown for the key.")]
        public Sprite sprite;
    }

    [Serializable]
    public class UiFamilyRule
    {
        [Tooltip("Gamepad product or layout name as the Input System reports it.")]
        public string hardwareName;
        [Tooltip("Gamepad family that this rule assigns, such as ds or xbox.")]
        public string family;
    }

    /// <summary>Button images per key and gamepad family.</summary>
    [CreateAssetMenu(menuName = "AGES/UI Flow/Glyph Set", fileName = "UiGlyphs")]
    [UnityEngine.Icon("Packages/com.twest.ages.uiflow/Editor/Icons/AgesUiflowAsset.png")]
    public class UiGlyphSet : ScriptableObject
    {
        [Tooltip("Button images, one per key and gamepad family.")]
        public List<UiGlyph> glyphs = new List<UiGlyph>();
        [Tooltip("Rules that map gamepad hardware names to a gamepad family.")]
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
