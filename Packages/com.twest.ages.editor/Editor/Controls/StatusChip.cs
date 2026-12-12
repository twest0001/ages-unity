// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>Shared state meanings; every system maps its states onto these colours.</summary>
    public enum AgesStatus { Off, Ok, Warn, Error, Busy }

    /// <summary>A small pill: coloured dot plus text.</summary>
    public sealed class StatusChip : VisualElement
    {
        readonly VisualElement _dot = new VisualElement();
        readonly Label _text = new Label();
        AgesStatus _status;

        public AgesStatus Status => _status;
        public string Text => _text.text;

        public StatusChip(AgesStatus status = AgesStatus.Off, string text = "")
        {
            AddToClassList("ages-chip");
            _dot.AddToClassList("ages-chip__dot");
            _text.AddToClassList("ages-chip__text");
            Add(_dot);
            Add(_text);
            Set(status, text);
        }

        public void Set(AgesStatus status, string text, string tip = null)
        {
            RemoveFromClassList(ClassFor(_status));
            _status = status;
            AddToClassList(ClassFor(status));
            _text.text = text;
            tooltip = tip ?? text;
        }

        public static string ClassFor(AgesStatus s) => "ages-chip--" + s.ToString().ToLowerInvariant();
    }
}
