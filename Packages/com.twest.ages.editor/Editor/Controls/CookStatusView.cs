// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Status of an asset that is cooked to a native blob: size, hash, when, stale or not,
    /// the last cook error, and a Cook button. docs/EDITOR-UX.md section 5.
    /// </summary>
    public sealed class CookStatusView : VisualElement
    {
        readonly StatusChip _chip = new StatusChip();
        readonly Label _detail = new Label();
        readonly Label _error = new Label();
        readonly Button _cook;

        public CookStatusView(Action cook)
        {
            AddToClassList("ages-cook");
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(_chip);
            _detail.AddToClassList("ages-muted");
            _detail.AddToClassList("ages-grow");
            _detail.AddToClassList("ages-ellipsis");
            row.Add(_detail);
            _cook = new Button(cook) { text = "Cook", tooltip = "Cook the native data now (normally done on save)." };
            row.Add(_cook);
            Add(row);
            _error.AddToClassList("ages-wrap-text");
            _error.AddToClassList("ages-cook__error");
            Add(_error);
            Set(0, 0, null, true, null);
        }

        public void Set(long bytes, ulong hash, DateTime? cookedUtc, bool stale, string error)
        {
            if (!string.IsNullOrEmpty(error)) _chip.Set(AgesStatus.Error, "Cook failed");
            else if (bytes == 0) _chip.Set(AgesStatus.Off, "Not cooked");
            else if (stale) _chip.Set(AgesStatus.Warn, "Stale", "The inputs changed since the last cook.");
            else _chip.Set(AgesStatus.Ok, "Cooked");
            _detail.tooltip = _detail.text = bytes == 0 ? "" :
                $"{StatsPanel.Bytes(bytes)} · hash {hash:x16}" + (cookedUtc.HasValue ? $" · {cookedUtc.Value.ToLocalTime():yyyy-MM-dd HH:mm}" : "");
            _error.text = error ?? "";
            _error.style.display = string.IsNullOrEmpty(error) ? DisplayStyle.None : DisplayStyle.Flex;
        }

        public void SetBusy(bool busy)
        {
            _cook.SetEnabled(!busy);
            if (busy) _chip.Set(AgesStatus.Busy, "Cooking…");
        }
    }
}
