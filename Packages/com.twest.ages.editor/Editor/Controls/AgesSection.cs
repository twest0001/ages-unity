// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// A titled, collapsible group. With a key, its open state is remembered per user
    /// (view data of the window or inspector).
    /// </summary>
    public sealed class AgesSection : Foldout
    {
        public AgesSection(string title, string persistKey = null, bool open = true)
        {
            text = title;
            value = open;
            AddToClassList("ages-section");
            if (!string.IsNullOrEmpty(persistKey)) viewDataKey = "ages-section-" + persistKey;
        }
    }

    /// <summary>A bordered card with an optional title.</summary>
    public sealed class AgesCard : VisualElement
    {
        public AgesCard(string title = null)
        {
            AddToClassList("ages-card");
            if (!string.IsNullOrEmpty(title))
            {
                var t = new Label(title);
                t.AddToClassList("ages-card__title");
                Add(t);
            }
        }
    }
}
