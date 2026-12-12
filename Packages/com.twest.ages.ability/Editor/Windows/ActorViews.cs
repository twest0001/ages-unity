// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ability.EditorTools
{
    /// <summary>Names for the ids the library reports.</summary>
    sealed class AbilityNames
    {
        readonly Dictionary<uint, string> _attributes = new Dictionary<uint, string>();

        public AbilityNames()
        {
            foreach (var schema in AbilityProject.Find<AttributeSchema>())
                foreach (var a in schema.attributes)
                    if (!string.IsNullOrEmpty(a.name)) _attributes[AgesName.Id(a.name)] = a.name;
        }

        public string Attribute(uint id) => _attributes.TryGetValue(id, out var n) ? n : "#" + id.ToString("x8");
        public static string Tag(uint id) => id == 0 ? "" : AssetStore.TagName(id);
        public static string Asset(ulong id) => AssetStore.Asset(id) is AbilityAsset a && a != null ? a.name : id.ToString("x16");

        static readonly string[] s_Events =
        {
            "", "Attribute", "Tag", "Effect applied", "Effect removed", "Effect stacks", "Effect time", "Effect inhibition",
            "Effect executed", "Effect blocked", "Cue", "Ability granted", "Ability removed", "Ability activated",
            "Ability ended", "Ability failed", "Ability committed", "Gameplay event", "Input", "Prediction",
        };

        public static string Kind(int kind) => kind >= 0 && kind < s_Events.Length ? s_Events[kind] : kind.ToString();

        public string Describe(AbilityWorld world, in AgesAbEvent e)
        {
            string who = world.Find(e.actor) is AbilityActor a && a != null ? a.name : "actor " + (e.actor.id & 0xffffff);
            string what;
            switch (e.kind)
            {
                case AgesAbilityH.AGES_AB_EV_ATTRIBUTE_CHANGED: what = $"{Attribute(e.tag)} {e.f1:0.##} → {e.f0:0.##}"; break;
                case AgesAbilityH.AGES_AB_EV_TAG_CHANGED: what = $"{Tag(e.tag)} {e.i1} → {e.i0}"; break;
                case AgesAbilityH.AGES_AB_EV_CUE: what = $"{Tag(e.tag)} ({new[] { "active", "while active", "executed", "removed" }[Mathf.Clamp(e.i0, 0, 3)]})"; break;
                case AgesAbilityH.AGES_AB_EV_ABILITY_FAILED: what = $"{Asset(e.asset)} (reason {e.i0}) {Tag(e.tag)}"; break;
                case AgesAbilityH.AGES_AB_EV_GAMEPLAY_EVENT: what = $"{Tag(e.tag)} {e.f0:0.##}"; break;
                case AgesAbilityH.AGES_AB_EV_INPUT: what = $"input {e.i0} {(e.i1 != 0 ? "pressed" : "released")}"; break;
                default: what = e.asset != 0 ? Asset(e.asset) : ""; break;
            }
            return $"{world.Time,7:0.00}  {who}  {Kind(e.kind)}  {what}";
        }
    }

    /// <summary>The last few hundred events as a list.</summary>
    sealed class EventList : VisualElement
    {
        readonly List<string> _lines = new List<string>();
        readonly ListView _list;
        string _filter = "";
        readonly List<string> _shown = new List<string>();
        bool _dirty = true;

        public EventList()
        {
            style.flexGrow = 1;
            var search = new UnityEditor.UIElements.ToolbarSearchField();
            search.RegisterValueChangedCallback(e =>
            {
                _filter = e.newValue ?? "";
                _dirty = true;
                Flush();
            });
            Add(search);
            _list = new ListView(_shown, 16, () => new Label(), (e, i) => ((Label)e).text = _shown[i])
            {
                selectionType = SelectionType.Single, showAlternatingRowBackgrounds = AlternatingRowBackground.ContentOnly,
            };
            _list.style.flexGrow = 1;
            _list.style.minHeight = 90;
            Add(_list);
        }

        public void Push(string line)
        {
            _lines.Add(line);
            if (_lines.Count > 500) _lines.RemoveRange(0, _lines.Count - 500);
            _dirty = true;
        }

        public void ClearLines()
        {
            _lines.Clear();
            _dirty = true;
            Flush();
        }

        public void Flush()
        {
            if (!_dirty) return;
            _dirty = false;
            _shown.Clear();
            foreach (var l in _lines)
                if (_filter.Length == 0 || l.IndexOf(_filter, StringComparison.OrdinalIgnoreCase) >= 0) _shown.Add(l);
            _list.RefreshItems();
            if (_shown.Count > 0) _list.ScrollToItem(_shown.Count - 1);
        }
    }

    /// <summary>Rows that are reused between refreshes, so values do not flicker or lose state.</summary>
    sealed class RowPool
    {
        readonly VisualElement _parent;
        readonly Func<VisualElement> _make;
        int _used;

        public RowPool(VisualElement parent, Func<VisualElement> make)
        {
            _parent = parent;
            _make = make;
        }

        public void Begin() => _used = 0;

        public VisualElement Next()
        {
            if (_used == _parent.childCount) _parent.Add(_make());
            var row = _parent[_used++];
            row.style.display = DisplayStyle.Flex;
            return row;
        }

        public void End()
        {
            for (int i = _used; i < _parent.childCount; i++) _parent[i].style.display = DisplayStyle.None;
        }
    }

    /// <summary>Attributes with their modifiers, tags, effects, abilities of one actor.</summary>
    sealed class ActorView
    {
        public readonly VisualElement Attributes = new VisualElement();
        public readonly VisualElement Tags = new VisualElement();
        public readonly VisualElement Effects = new VisualElement();
        public readonly VisualElement Abilities = new VisualElement();

        readonly RowPool _attributes, _tags, _effects, _abilities;
        readonly List<AgesAbModInfo> _mods = new List<AgesAbModInfo>();
        readonly List<(uint tag, int count)> _tagList = new List<(uint, int)>();
        readonly List<AgesAbEffect> _effectList = new List<AgesAbEffect>();
        readonly List<AgesAbGrant> _grants = new List<AgesAbGrant>();
        readonly List<AgesAbActivation> _activations = new List<AgesAbActivation>();

        public ActorView()
        {
            _attributes = new RowPool(Attributes, () =>
            {
                var fold = new Foldout { value = false };
                fold.Add(new Label());
                return fold;
            });
            _tags = new RowPool(Tags, () => new Label());
            _effects = new RowPool(Effects, () =>
            {
                var row = Row();
                var bar = new ProgressBar { style = { flexGrow = 1 } };
                row.Add(bar);
                row.Add(new Button { text = "Remove" });
                return row;
            });
            _abilities = new RowPool(Abilities, () =>
            {
                var row = Row();
                row.Add(new Label { style = { flexGrow = 1 } });
                row.Add(new Button { text = "Activate" });
                row.Add(new Button { text = "Cancel" });
                return row;
            });
        }

        static VisualElement Row()
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            return row;
        }

        static void OnClick(Button button, Action action)
        {
            button.clickable = new Clickable(action);
        }

        public void Clear()
        {
            foreach (var pool in new[] { _attributes, _tags, _effects, _abilities })
            {
                pool.Begin();
                pool.End();
            }
        }

        public void Refresh(AbilityWorld world, AgesAbActor actor, AttributeSchema schema, AbilityNames names)
        {
            _attributes.Begin();
            if (schema != null)
                foreach (var a in schema.attributes)
                {
                    uint id = AgesName.Id(a.name);
                    var fold = (Foldout)_attributes.Next();
                    fold.text = $"{a.name}   {world.Get(actor, id):0.##}   (base {world.GetBase(actor, a.name):0.##})";
                    if (!fold.value) continue;
                    world.Modifiers(actor, id, _mods);
                    ((Label)fold.contentContainer[0]).text = _mods.Count == 0
                        ? "No modifiers"
                        : string.Join("\n", _mods.Select(m =>
                        {
                            string from = world.TryInfo(m.effect, out var info) ? AbilityNames.Asset(info.def) : "?";
                            return $"{(ModOp)m.op} {m.magnitude:0.###}  ch {m.channel}  from {from}{(m.qualifies != 0 ? "" : "  (tags not met)")}";
                        }));
                }
            _attributes.End();

            _tags.Begin();
            world.Tags(actor, _tagList);
            foreach (var (tag, count) in _tagList) ((Label)_tags.Next()).text = $"{AbilityNames.Tag(tag)}  ×{count}";
            if (_tagList.Count == 0) ((Label)_tags.Next()).text = "No tags";
            _tags.End();

            _effects.Begin();
            world.Effects(actor, _effectList);
            foreach (var effect in _effectList)
            {
                if (!world.TryInfo(effect, out var info)) continue;
                var row = _effects.Next();
                var bar = (ProgressBar)row[0];
                bool timed = info.duration > 0;
                bar.value = timed ? 100f * info.time_remaining / info.duration : 100;
                bar.title = $"{AbilityNames.Asset(info.def)}  ×{info.stack_count}  " +
                            (timed ? $"{info.time_remaining:0.0}s / {info.duration:0.0}s" : "infinite") +
                            ((info.flags & AgesAbilityH.AGES_AB_EFFECT_INHIBITED) != 0 ? "  (off)" : "");
                var handle = effect;
                OnClick((Button)row[1], () => world.Remove(handle));
            }
            _effects.End();

            _abilities.Begin();
            world.Grants(actor, _grants);
            world.Activations(actor, _activations);
            foreach (var grant in _grants)
            {
                var info = world.Info(grant);
                var can = world.CanActivate(grant);
                var row = _abilities.Next();
                string state = info.active_count > 0 ? $"active ×{info.active_count}"
                    : can.result == AgesAbilityH.AGES_AB_ACT_OK ? "ready"
                    : can.cooldown_remaining > 0 ? $"cooldown {can.cooldown_remaining:0.0}s"
                    : $"blocked ({can.result}) {AbilityNames.Tag(can.fail_tag)}";
                ((Label)row[0]).text = $"{AbilityNames.Asset(info.def)}  L{info.level:0.#}  input {info.input_id}  · {state}";
                var g = grant;
                ulong def = info.def;
                OnClick((Button)row[1], () => world.TryActivate(g));
                OnClick((Button)row[2], () =>
                {
                    var live = new List<AgesAbActivation>();
                    world.Activations(actor, live);
                    foreach (var activation in live)
                        if (world.TryInfo(activation, out var ai) && ai.def == def) world.End(activation, true);
                });
                row[2].SetEnabled(info.active_count > 0);
            }
            _abilities.End();
        }
    }
}
