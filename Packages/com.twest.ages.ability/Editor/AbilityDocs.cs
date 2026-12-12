// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Ability.EditorTools
{
    static class AbilityDocs
    {
        public const string Root = "Packages/com.twest.ages.ability/Documentation~/";
        public const string Overview = Root + "ability.md";
        public const string Formulas = Root + "formulas.md";
        public const string Tools = Root + "tools.md";

        public static Texture2D Icon(string name) =>
            AssetDatabase.LoadAssetAtPath<Texture2D>($"Packages/com.twest.ages.ability/Editor/Icons/{name}.png");
    }
}
