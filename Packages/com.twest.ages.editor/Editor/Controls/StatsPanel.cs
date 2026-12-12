// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Two-column live key/value grid. Values that change flash in the accent colour.
    /// Rows keep their first-set order. Set() never allocates a row twice.
    /// </summary>
    public sealed class StatsPanel : VisualElement
    {
        sealed class Row
        {
            public Label Value;
            public string Last;
            public string StatusClass;
        }

        readonly Dictionary<string, Row> _rows = new Dictionary<string, Row>();

        public StatsPanel() => AddToClassList("ages-stats");

        public void Set(string key, string value, AgesStatus? status = null)
        {
            if (!_rows.TryGetValue(key, out var row))
            {
                var line = new VisualElement();
                line.AddToClassList("ages-stats__row");
                var k = new Label(key);
                k.AddToClassList("ages-stats__key");
                var v = new Label();
                v.AddToClassList("ages-stats__value");
                line.Add(k);
                line.Add(v);
                Add(line);
                row = new Row { Value = v };
                _rows[key] = row;
            }
            if (row.Last != null && row.Last != value)
            {
                row.Value.AddToClassList("ages-stats__value--changed");
                row.Value.schedule.Execute(() => row.Value.RemoveFromClassList("ages-stats__value--changed")).StartingIn(300);
            }
            row.Last = value;
            row.Value.text = value;
            string cls = status switch
            {
                AgesStatus.Ok => "ages-stats__value--ok",
                AgesStatus.Warn => "ages-stats__value--warn",
                AgesStatus.Error => "ages-stats__value--error",
                _ => null,
            };
            if (row.StatusClass != cls)
            {
                if (row.StatusClass != null) row.Value.RemoveFromClassList(row.StatusClass);
                if (cls != null) row.Value.AddToClassList(cls);
                row.StatusClass = cls;
            }
        }

        public void ClearRows()
        {
            _rows.Clear();
            Clear();
        }

        /// <summary>1536 → "1.5 KiB".</summary>
        public static string Bytes(double bytes)
        {
            string[] units = { "B", "KiB", "MiB", "GiB" };
            int u = 0;
            while (bytes >= 1024 && u < units.Length - 1) { bytes /= 1024; u++; }
            return u == 0 ? $"{bytes:F0} {units[u]}" : $"{bytes:F1} {units[u]}";
        }
    }
}
