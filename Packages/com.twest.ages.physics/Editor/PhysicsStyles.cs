// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Physics.EditorTools
{
    static class PhysicsStyles
    {
        public const string Package = "com.twest.ages.physics";
        public const string Docs = "Packages/com.twest.ages.physics/Documentation~/index.md";
        public static readonly Color Accent = new Color(1f, 0.631f, 0.149f);

        public static void Apply(VisualElement root)
        {
            var sheet = AssetDatabase.LoadAssetAtPath<StyleSheet>("Packages/" + Package + "/Editor/UI/Physics.uss");
            if (sheet != null) root.styleSheets.Add(sheet);
        }

        /// <summary>The line that says which physics world an object belongs to.</summary>
        public static VisualElement Banner(string text)
        {
            var banner = new VisualElement();
            banner.AddToClassList("ages-phys-banner");
            var label = new Label(text);
            label.AddToClassList("ages-phys-banner__text");
            banner.Add(label);
            return banner;
        }
    }
}
