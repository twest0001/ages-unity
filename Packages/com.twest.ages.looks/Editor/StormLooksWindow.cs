// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Storm;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Looks.Editor
{
    /// <summary>One place for the look of every phase and the lights-come-back-on wave.</summary>
    [AgesCapture(900, 700)]
    public sealed class StormLooksWindow : AgesWindow
    {
        protected override string Title => "Storm Looks";
        protected override string DocsUrl => LookEditorKit.Docs;
        protected override int RefreshMs => 250;

        ObjectField _blenderField;
        ObjectField _setField;
        VisualElement _slots;
        StatsPanel _lights;
        LookSet _shownSet;
        Button _outBtn, _restoreBtn;

        [MenuItem("Window/AGES/Storm Looks/Storm Looks", false, 3210)]
        [AgesTool(LookEditorKit.Package, "Storm Looks", Description = "A look for each phase of the storm and the lights-come-back-on wave.")]
        public static StormLooksWindow Open() => GetWindow<StormLooksWindow>();

        LookBlender Blender => _blenderField?.value as LookBlender;

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);

            var top = new VisualElement();
            top.AddToClassList("ages-row");
            top.AddToClassList("ages-wrap");
            _blenderField = new ObjectField("Look Blender") { objectType = typeof(LookBlender), allowSceneObjects = true };
            _blenderField.AddToClassList("ages-grow");
            _blenderField.value = LookEditorKit.FindBlender();
            _blenderField.RegisterValueChangedCallback(_ => { _shownSet = null; Refresh(); });
            top.Add(_blenderField);
            top.Add(new Button(() => _blenderField.value = LookEditorKit.AddLooks()) { text = "Add looks to scene", tooltip = "Adds a Look Blender with the default looks and a Lights Restore (one Undo step)." });
            scroll.Add(top);

            _setField = new ObjectField("Look set") { objectType = typeof(LookSet), allowSceneObjects = false };
            _setField.RegisterValueChangedCallback(e =>
            {
                var b = Blender;
                if (b == null || b.looks == e.newValue) return;
                Undo.RecordObject(b, "Change look set");
                b.looks = e.newValue as LookSet;
                EditorUtility.SetDirty(b);
                _shownSet = null;
            });
            scroll.Add(_setField);

            var looks = new AgesSection("Looks", "Ages.Looks.Slots");
            _slots = new VisualElement();
            looks.Add(_slots);
            var bar = new VisualElement();
            bar.AddToClassList("ages-row");
            bar.Add(new Button(LookPreview.StopAll) { text = "Stop preview", tooltip = "Puts the sun, sky, fog and post-processing back as authored." });
            looks.Add(bar);
            scroll.Add(looks);

            var lights = new AgesSection("Lights come back on", "Ages.Looks.Lights");
            _lights = new StatsPanel();
            lights.Add(_lights);
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            _outBtn = new Button(() => Wave(true)) { text = "Power out" };
            _restoreBtn = new Button(() => Wave(false)) { text = "Lights back on" };
            _restoreBtn.AddToClassList("ages-primary");
            row.Add(_outBtn);
            row.Add(_restoreBtn);
            row.Add(new Button(() => { LookPreview.StopAll(); }) { text = "Reset" });
            lights.Add(row);
            scroll.Add(lights);
        }

        StormLightsRestore Wave() => Object.FindAnyObjectByType<StormLightsRestore>();

        void Wave(bool outage)
        {
            var w = Wave();
            if (w == null) return;
            if (Application.isPlaying) { if (outage) w.PowerOut(); else w.BeginRestore(); }
            else if (outage) LookPreview.PowerOut(w); else LookPreview.Restore(w);
        }

        void RebuildSlots(LookSet set)
        {
            _slots.Clear();
            foreach (StormPhaseKind kind in System.Enum.GetValues(typeof(StormPhaseKind)))
            {
                var preset = set != null ? set.Get(kind) : null;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                var name = new Label(ObjectNames.NicifyVariableName(kind.ToString()));
                name.style.minWidth = 130;
                row.Add(name);
                var field = new ObjectField { objectType = typeof(LookPreset), allowSceneObjects = false, value = preset };
                field.AddToClassList("ages-grow");
                var k = kind;
                field.RegisterValueChangedCallback(e =>
                {
                    if (set == null) return;
                    Undo.RecordObject(set, "Change look");
                    int i = set.slots.FindIndex(s => s.kind == k);
                    var slot = new LookSlot { kind = k, preset = e.newValue as LookPreset };
                    if (i >= 0) set.slots[i] = slot; else set.slots.Add(slot);
                    EditorUtility.SetDirty(set);
                });
                row.Add(field);
                row.Add(new Button(() =>
                {
                    var b = Blender;
                    var p = set != null ? set.Get(k) : null;
                    if (b != null) LookPreview.Look(b, p != null ? p.values : LookValues.Neutral);
                }) { text = "Preview", tooltip = "Shows this look in the scene." });
                row.Add(new Button(() => { var p = set != null ? set.Get(k) : null; if (p != null) Selection.activeObject = p; }) { text = "Edit" });
                _slots.Add(row);
            }
        }

        protected override void OnRefresh()
        {
            if (_blenderField == null) return;
            var b = Blender;
            if (b == null) { b = LookEditorKit.FindBlender(); if (b != null) _blenderField.SetValueWithoutNotify(b); }
            var issues = new List<AgesIssue>();
            if (b == null)
            {
                issues.Add(AgesIssue.Info("No Look Blender in the open scene.").WithFix("Add looks to the scene", () => _blenderField.value = LookEditorKit.AddLooks()));
                _lights.ClearRows();
                Issues.Set(issues);
                return;
            }
            if (b.looks != _shownSet || _slots.childCount == 0)
            {
                _shownSet = b.looks;
                _setField.SetValueWithoutNotify(b.looks);
                RebuildSlots(b.looks);
            }
            if (b.looks == null)
                issues.Add(AgesIssue.Error("The blender has no look set.", b).WithFix("Create the default looks", () => { Undo.RecordObject(b, "Create looks"); b.looks = LookEditorKit.CreateDefaultSet(); EditorUtility.SetDirty(b); }));
            else
            {
                var set = b.looks;
                var missing = System.Enum.GetValues(typeof(StormPhaseKind)).Cast<StormPhaseKind>().Where(k => set.Get(k) == null).ToList();
                if (missing.Count > 0)
                    issues.Add(AgesIssue.Warning($"{missing.Count} phase kinds have no look.", set).WithFix("Add the default looks", () => { LookEditorKit.FillMissing(set); _shownSet = null; }));
            }
            var w = Wave();
            int houses = StormHouseLight.All.Count;
            _lights.Set("House lights", houses.ToString(), houses > 0 ? AgesStatus.Ok : AgesStatus.Warn);
            if (w != null)
            {
                _lights.Set("State", w.IsRestoring ? "restoring" : w.IsPowerOut ? "power out" : "powered");
                _lights.Set("Restore takes", $"about {w.RestoreDuration:0} s");
            }
            _restoreBtn.SetEnabled(w != null && houses > 0);
            _outBtn.SetEnabled(w != null && houses > 0);
            if (w == null) issues.Add(AgesIssue.Info("No Lights Restore in the scene.").WithFix("Add Lights Restore", () => Undo.AddComponent<StormLightsRestore>(b.gameObject)));
            if (houses == 0)
            {
                int n = LookEditorKit.UnmarkedLightCount();
                var i = AgesIssue.Warning("No house lights: mark the lights of your houses and lamps so the wave can switch them.");
                if (n > 0) i.WithFix($"Mark the {n} point and spot lights as house lights", () => LookEditorKit.MarkHouseLights());
                issues.Add(i);
            }
            Issues.Set(issues);
        }

        protected override string StatusText() => LookPreview.IsActive ? "Previewing: Stop preview puts the scene back" : base.StatusText();
    }
}
