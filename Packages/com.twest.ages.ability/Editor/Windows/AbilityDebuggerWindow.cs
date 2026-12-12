// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ability.EditorTools
{
    /// <summary>Inspects a live ability actor in Play mode.</summary>
    [AgesCapture(860, 600)]
    public sealed class AbilityDebuggerWindow : AgesWindow, IHandleSource
    {
        static readonly string[] s_Tabs = { "Attributes", "Tags", "Effects", "Abilities", "Events", "Prediction" };

        [SerializeField] int tab;
        AbilityActor _actor;
        AbilityWorld _hooked;
        ActorView _view;
        EventList _events;
        AbilityNames _names;
        HandlePicker _picker;
        readonly List<VisualElement> _pages = new List<VisualElement>();
        readonly List<ToolbarToggle> _toggles = new List<ToolbarToggle>();
        Label _empty, _prediction;

        protected override string SystemName => "ability";
        protected override string SystemPackage => "com.twest.ages.ability";
        protected override string DocsUrl => AbilityDocs.Tools;
        protected override int RefreshMs => 100;

        [MenuItem("Window/AGES/Abilities/Ability Debugger", priority = 10)]
        [AgesTool("com.twest.ages.ability", "Ability Debugger", Description = "Attributes, tags, effects and abilities of live actors.", Order = 10)]
        public static void Open() => Open(null);

        public static void Open(AbilityActor actor)
        {
            var window = GetWindow<AbilityDebuggerWindow>();
            window.Show();
            if (actor != null)
            {
                window._picker.FollowSelection = false;
                window.Select(actor);
            }
        }

        void OnEnable() => titleContent = new GUIContent("Ability Debugger", AbilityDocs.Icon("AbilityActor"));

        protected override void BuildContent(VisualElement content)
        {
            _names = new AbilityNames();
            _picker = new HandlePicker("Actor", this);
            _picker.Changed += id => Select(Find(id));
            content.Add(_picker);

            var bar = new Toolbar();
            _toggles.Clear();
            _pages.Clear();
            for (int i = 0; i < s_Tabs.Length; i++)
            {
                int index = i;
                var toggle = new ToolbarToggle { text = s_Tabs[i], value = i == tab };
                toggle.RegisterValueChangedCallback(_ => ShowTab(index));
                _toggles.Add(toggle);
                bar.Add(toggle);
            }
            content.Add(bar);

            _empty = new Label("Enter Play mode and pick an actor (or select one in the Hierarchy).");
            _empty.AddToClassList("ages-muted");
            _empty.AddToClassList("ages-wrap-text");
            content.Add(_empty);

            _view = new ActorView();
            _events = new EventList();
            _prediction = new Label();
            _prediction.AddToClassList("ages-wrap-text");
            foreach (var page in new[] { _view.Attributes, _view.Tags, _view.Effects, _view.Abilities, (VisualElement)_events, _prediction })
            {
                VisualElement host = page == _events ? page : new ScrollView();
                if (host != page) host.Add(page);
                host.style.flexGrow = 1;
                content.Add(host);
                _pages.Add(host);
            }
            ShowTab(tab);
        }

        void ShowTab(int index)
        {
            tab = index;
            for (int i = 0; i < _pages.Count; i++)
            {
                _pages[i].style.display = i == index ? DisplayStyle.Flex : DisplayStyle.None;
                _toggles[i].SetValueWithoutNotify(i == index);
            }
            Refresh();
        }

        static IEnumerable<AbilityActor> LiveActors() => AbilityWorld.Live.SelectMany(w => w.Actors).Where(a => a != null);
        static ulong Key(AbilityActor a) => (ulong)a.GetHashCode() + 1;
        static AbilityActor Find(ulong id) => LiveActors().FirstOrDefault(a => Key(a) == id);

        string IHandleSource.Title => "ability actor";
        IEnumerable<HandleItem> IHandleSource.Items() => LiveActors().Select(a => new HandleItem { Id = Key(a), Path = a.name });

        bool IHandleSource.TryFromGameObject(GameObject go, out ulong id)
        {
            var actor = go != null ? go.GetComponentInParent<AbilityActor>() : null;
            id = actor != null && actor.IsRegistered ? Key(actor) : 0;
            return id != 0;
        }

        void Select(AbilityActor actor)
        {
            if (actor == _actor) return;
            Unhook();
            _actor = actor;
            _events.ClearLines();
            _view.Clear();
            _names = new AbilityNames();
            if (actor != null) _picker.SetValue(Key(actor), actor.name);
            Refresh();
        }

        void Unhook()
        {
            if (_hooked != null) _hooked.Event -= OnEvent;
            _hooked = null;
        }

        void OnEvent(AbilityWorld world, in AgesAbEvent e)
        {
            if (_actor != null && (e.actor.id == _actor.Handle.id || e.other.id == _actor.Handle.id))
                _events.Push(_names.Describe(world, e));
        }

        void OnSelectionChange()
        {
            if (_picker == null || !_picker.FollowSelection) return;
            var picked = Selection.activeGameObject != null ? Selection.activeGameObject.GetComponentInParent<AbilityActor>() : null;
            if (picked != null) Select(picked);
        }

        protected override void OnRefresh()
        {
            if (_actor == null && _picker.FollowSelection && Selection.activeGameObject != null)
            {
                var picked = Selection.activeGameObject.GetComponentInParent<AbilityActor>();
                if (picked != null && picked.IsRegistered) Select(picked);
            }
            bool live = _actor != null && _actor.IsRegistered;
            _empty.style.display = live ? DisplayStyle.None : DisplayStyle.Flex;
            if (!live)
            {
                _view.Clear();
                return;
            }
            if (_hooked != _actor.World)
            {
                Unhook();
                _hooked = _actor.World;
                _hooked.Event += OnEvent;
            }
            _view.Refresh(_actor.World, _actor.Handle, _actor.schema, _names);
            _prediction.text = "Standalone world: nothing is predicted. Prediction keys show here for networked worlds.";
            _events.Flush();
        }

        void OnDisable() => Unhook();
    }
}
