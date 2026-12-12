// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine.UIElements;

namespace Ages.UiFlow
{
    /// <summary>A button prompt: glyph, label and hold progress.</summary>
    [UxmlElement]
    public partial class ActionGlyph : VisualElement
    {
        readonly VisualElement m_Icon = new VisualElement();
        readonly Label m_Label = new Label();
        readonly VisualElement m_Hold = new VisualElement();

        public ActionGlyph()
        {
            AddToClassList("ages-action-glyph");
            style.flexDirection = FlexDirection.Row;
            style.alignItems = Align.Center;
            style.marginRight = 16;
            m_Icon.style.width = 28;
            m_Icon.style.height = 28;
            m_Hold.AddToClassList("ages-action-glyph__hold");
            m_Hold.style.position = Position.Absolute;
            m_Hold.style.left = 0;
            m_Hold.style.bottom = 0;
            m_Hold.style.height = 3;
            m_Hold.style.backgroundColor = UnityEngine.Color.white;
            Add(m_Icon);
            Add(m_Label);
            Add(m_Hold);
        }

        public void Set(in UiBarEntry entry)
        {
            m_Label.text = entry.DisplayName;
            m_Icon.style.backgroundImage = entry.Glyph != null ? new StyleBackground(entry.Glyph) : new StyleBackground();
            m_Icon.style.display = entry.Glyph != null ? DisplayStyle.Flex : DisplayStyle.None;
            m_Hold.style.width = Length.Percent(entry.HoldProgress * 100f);
        }
    }

    /// <summary>The prompts of the actions that can be used now.</summary>
    [UxmlElement]
    public partial class ActionBar : VisualElement
    {
        AgesUiFlowPlayer m_Player;

        public ActionBar()
        {
            AddToClassList("ages-action-bar");
            style.flexDirection = FlexDirection.Row;
            RegisterCallback<DetachFromPanelEvent>(_ => Bind(null));
        }

        public void Bind(AgesUiFlowPlayer player)
        {
            if (m_Player != null) m_Player.ActionBarChanged -= Rebuild;
            m_Player = player;
            if (m_Player != null) m_Player.ActionBarChanged += Rebuild;
            Rebuild();
        }

        void Rebuild()
        {
            var entries = m_Player != null ? m_Player.ActionBarEntries() : null;
            int count = entries?.Count ?? 0;
            while (childCount > count) RemoveAt(childCount - 1);
            while (childCount < count) Add(new ActionGlyph());
            for (int i = 0; i < count; i++) ((ActionGlyph)this[i]).Set(entries[i]);
        }
    }
}
