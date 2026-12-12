// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Tag picker. Single mode: one tag and a dropdown. Multiple mode: chips with remove
    /// buttons and "+". Tags missing from every registry are outlined in the error colour,
    /// with "Add to registry" in the tooltip menu when a source can add.
    /// </summary>
    public sealed class TagField : VisualElement
    {
        readonly bool _multiple;
        readonly string _root;
        readonly Func<IEnumerable<TagInfo>> _source;
        readonly VisualElement _chips = new VisualElement();
        readonly Button _open;
        readonly List<string> _values = new List<string>();
        bool _mixed;

        public event Action Changed;

        public string Value => _values.Count > 0 ? _values[0] : "";
        public IReadOnlyList<string> Values => _values;

        /// <param name="source">Tags to offer; null = every registered source (AgesTagSources).</param>
        public TagField(string label, bool multiple = false, string root = null, Func<IEnumerable<TagInfo>> source = null)
        {
            _multiple = multiple;
            _root = root;
            _source = source;
            AddToClassList("unity-base-field");
            AddToClassList("unity-base-field__aligned");
            AddToClassList("ages-tag-field");
            if (!string.IsNullOrEmpty(label))
            {
                var l = new Label(label);
                l.AddToClassList("unity-base-field__label");
                Add(l);
            }
            var input = new VisualElement();
            input.AddToClassList("unity-base-field__input");
            input.AddToClassList("ages-row");
            input.style.flexGrow = 1;
            _chips.AddToClassList("ages-tag-field__chips");
            input.Add(_chips);
            _open = new Button(Open) { text = multiple ? "+" : "▾", tooltip = multiple ? "Add a tag" : "Choose a tag" };
            _open.AddToClassList("ages-icon-button");
            input.Add(_open);
            Add(input);
            Render();
        }

        public void SetValueWithoutNotify(string value) => SetValuesWithoutNotify(string.IsNullOrEmpty(value) ? Array.Empty<string>() : new[] { value });

        public void SetValuesWithoutNotify(IEnumerable<string> values)
        {
            _values.Clear();
            _values.AddRange(values.Where(v => !string.IsNullOrEmpty(v)));
            Render();
        }

        /// <summary>Multi-object editing with different values: shows "—".</summary>
        public void ShowMixed(bool mixed)
        {
            _mixed = mixed;
            Render();
        }

        List<TagInfo> Known() => _source != null ? _source().ToList() : AgesTagSources.All(_root);

        void Render()
        {
            _chips.Clear();
            if (_mixed)
            {
                var m = new Label("—");
                m.AddToClassList("ages-mixed");
                _chips.Add(m);
                return;
            }
            if (_values.Count == 0)
            {
                var none = new Label(_multiple ? "No tags" : "None");
                none.AddToClassList("ages-muted");
                _chips.Add(none);
                return;
            }
            var known = new HashSet<string>(Known().Select(t => t.Name), StringComparer.OrdinalIgnoreCase);
            foreach (string v in _values.ToList())
            {
                string tag = v;
                var chip = new VisualElement();
                chip.AddToClassList("ages-tag");
                bool unknown = !known.Contains(tag);
                chip.EnableInClassList("ages-tag--unknown", unknown);
                chip.tooltip = unknown ? $"'{tag}' is not in any tag registry." + (AgesTagSources.CanAdd ? " Right-click to add it." : "") : tag;
                chip.Add(new Label(tag));
                if (unknown && AgesTagSources.CanAdd)
                    chip.AddManipulator(new ContextualMenuManipulator(e =>
                        e.menu.AppendAction("Add to tag registry", _ => { AgesTagSources.Add(tag); Render(); })));
                if (_multiple)
                {
                    var remove = new Button(() =>
                    {
                        _values.Remove(tag);
                        Render();
                        Changed?.Invoke();
                    }) { text = "×", tooltip = "Remove" };
                    remove.AddToClassList("ages-tag__remove");
                    chip.Add(remove);
                }
                else
                {
                    chip.RegisterCallback<ClickEvent>(_ => Open());
                }
                _chips.Add(chip);
            }
        }

        void Open()
        {
            var known = Known();
            var byName = known.ToDictionary(t => t.Name, StringComparer.OrdinalIgnoreCase);
            var entries = new List<AgesDropdown.Entry>();
            if (!_multiple) entries.Add(new AgesDropdown.Entry { Path = "None", Payload = "" });
            entries.AddRange(known.Select(t => new AgesDropdown.Entry
            {
                Path = AgesTagSources.Path(t, byName),
                Payload = t.Name,
                Checked = _values.Contains(t.Name, StringComparer.OrdinalIgnoreCase),
            }));
            AgesDropdown.Show(_open, string.IsNullOrEmpty(_root) ? "Tags" : _root, entries, o =>
            {
                string tag = (string)o;
                if (_multiple)
                {
                    if (tag.Length == 0 || _values.Contains(tag, StringComparer.OrdinalIgnoreCase)) return;
                    _values.Add(tag);
                }
                else
                {
                    _values.Clear();
                    if (tag.Length > 0) _values.Add(tag);
                }
                _mixed = false;
                Render();
                Changed?.Invoke();
            });
        }
    }
}
