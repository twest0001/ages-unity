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
    /// <summary>Applies effects to a throw-away actor and plays time, without entering Play mode.</summary>
    [AgesCapture(900, 640)]
    public sealed class EffectSimulatorWindow : AgesWindow
    {
        [SerializeField] AttributeSchema schema;
        [SerializeField] EffectDefinition effect;
        [SerializeField] float level = 1;

        AbilityWorld _world;
        AgesAbActor _target, _source;
        ActorView _view;
        EventList _events;
        PlotView _plot;
        List<uint> _plotted = new List<uint>();
        AbilityNames _names;
        VisualElement _plotHost;
        ToolbarToggle _play;
        double _lastTick;

        protected override string SystemName => "ability";
        protected override string SystemPackage => "com.twest.ages.ability";
        protected override string DocsUrl => AbilityDocs.Tools;
        protected override int RefreshMs => 50;

        [MenuItem("Window/AGES/Abilities/Effect Simulator", priority = 20)]
        [AgesTool("com.twest.ages.ability", "Effect Simulator", Description = "Apply effects and play time without entering Play mode.", Order = 20)]
        public static void Open() => Open(Selection.activeObject as EffectDefinition);

        public static void Open(EffectDefinition target)
        {
            var window = GetWindow<EffectSimulatorWindow>();
            if (target != null) window.effect = target;
            window.Show();
            window.rootVisualElement.Q<ObjectField>("effect")?.SetValueWithoutNotify(window.effect);
        }

        void OnEnable() => titleContent = new GUIContent("Effect Simulator", AbilityDocs.Icon("EffectDefinition"));

        protected override void BuildContent(VisualElement content)
        {
            if (schema == null) schema = AbilityProject.Find<AttributeSchema>().FirstOrDefault();
            if (effect == null) effect = AbilityProject.Find<EffectDefinition>().FirstOrDefault();

            var setup = new VisualElement();
            var schemaField = new ObjectField("Attribute schema") { objectType = typeof(AttributeSchema), value = schema };
            schemaField.RegisterValueChangedCallback(e =>
            {
                schema = e.newValue as AttributeSchema;
                Restart();
            });
            var levelField = new FloatField("Level") { value = level };
            levelField.RegisterValueChangedCallback(e => level = e.newValue);
            var effectField = new ObjectField("Effect") { name = "effect", objectType = typeof(EffectDefinition), value = effect };
            effectField.RegisterValueChangedCallback(e => effect = e.newValue as EffectDefinition);
            setup.Add(schemaField);
            setup.Add(levelField);
            setup.Add(effectField);
            content.Add(setup);

            var controls = new Toolbar();
            controls.Add(new ToolbarButton(Apply) { text = "Apply effect", tooltip = "Source: a second actor of the same schema" });
            controls.Add(new ToolbarButton(() => Advance(0.1f)) { text = "+0.1 s" });
            controls.Add(new ToolbarButton(() => Advance(1f)) { text = "+1 s" });
            _play = new ToolbarToggle { text = "Play" };
            _play.RegisterValueChangedCallback(_ => _lastTick = EditorApplication.timeSinceStartup);
            controls.Add(_play);
            controls.Add(new ToolbarButton(Restart) { text = "Restart" });
            content.Add(controls);

            var columns = new TwoPaneSplitView(0, 440, TwoPaneSplitViewOrientation.Horizontal);
            columns.style.flexGrow = 1;
            var left = new ScrollView();
            _view = new ActorView();
            _plotHost = new VisualElement();
            left.Add(_plotHost);
            var attributes = new AgesSection("Attributes", "ages.ability.sim.attributes");
            attributes.Add(_view.Attributes);
            var effects = new AgesSection("Effects", "ages.ability.sim.effects");
            effects.Add(_view.Effects);
            var tags = new AgesSection("Tags", "ages.ability.sim.tags");
            tags.Add(_view.Tags);
            left.Add(attributes);
            left.Add(effects);
            left.Add(tags);
            columns.Add(left);
            _events = new EventList();
            columns.Add(_events);
            content.Add(columns);
            Restart();
        }

        void Restart()
        {
            Shutdown();
            _events?.ClearLines();
            _view?.Clear();
            _names = new AbilityNames();
            if (_plotHost != null)
            {
                _plotHost.Clear();
                _plot = new PlotView();
                _plotHost.Add(_plot);
            }
            _plotted.Clear();
            if (schema == null) return;
            try
            {
                AbilityProject.Link(AbilityProject.Assets(), AbilityProject.MergedTags(), AbilityProject.MergedCues());
                _world = AbilityWorld.Create(null, new AbilityWorldSettings { seed = 1, maxActorsHint = 4 });
                _world.Cues.Muted = true;
                _world.Event += OnEvent;
                _target = _world.CreateActor(schema, level);
                _source = _world.CreateActor(schema, level);
                _world.Watch(_target, AgesAbilityH.AGES_AB_WATCH_ALL_ATTRIBUTES, 0);
                _world.Watch(_target, AgesAbilityH.AGES_AB_WATCH_ALL_TAGS, 0);
                foreach (var a in schema.attributes.Where(a => !a.meta).Take(8))
                {
                    _plot.AddSeries(a.name, 300);
                    _plotted.Add(AgesName.Id(a.name));
                }
                Sample();
                Issues.Set(Array.Empty<AgesIssue>());
            }
            catch (Exception e)
            {
                Shutdown();
                Issues.Set(new[] { AgesIssue.Error(e.Message, schema) });
            }
            Refresh();
        }

        void OnEvent(AbilityWorld world, in AgesAbEvent e) => _events.Push(_names.Describe(world, e));

        void Apply()
        {
            if (_world == null || effect == null) return;
            try
            {
                var result = _world.Apply(effect, _target, _source, level);
                if (result.result < 0) _events.Push($"{_world.Time,7:0.00}  {effect.name} was blocked ({result.result})");
            }
            catch (Exception e) { Issues.Set(new[] { AgesIssue.Error(e.Message, effect) }); }
            Sample();
            Refresh();
        }

        void Advance(float seconds)
        {
            if (_world == null) return;
            // Small steps so periods and expiry happen in order.
            for (float left = seconds; left > 1e-5f; left -= 0.1f)
            {
                _world.Step(Mathf.Min(left, 0.1f));
                Sample();
            }
            Refresh();
        }

        void Sample()
        {
            for (int i = 0; i < _plotted.Count; i++) _plot.Push(i, _world.Get(_target, _plotted[i]));
        }

        protected override void OnRefresh()
        {
            if (_world == null || !_world.IsCreated) return;
            if (_play.value)
            {
                double now = EditorApplication.timeSinceStartup;
                float dt = Mathf.Min((float)(now - _lastTick), 0.25f);
                _lastTick = now;
                if (dt > 0)
                {
                    _world.Step(dt);
                    Sample();
                }
            }
            _view.Refresh(_world, _target, schema, _names);
            _events.Flush();
        }

        void Shutdown()
        {
            _world?.Dispose();
            _world = null;
        }

        void OnDisable() => Shutdown();
    }
}
