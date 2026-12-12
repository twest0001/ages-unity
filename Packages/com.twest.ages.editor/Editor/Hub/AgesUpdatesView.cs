// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>The Hub's "Updates from GitHub" card: check, Update all, release notes, and the automatic-update settings.</summary>
    public sealed class AgesUpdatesView : VisualElement
    {
        readonly AgesCatalog _catalog;
        readonly Func<InstallPlan, InstallJob> _run;
        readonly Func<bool> _busy;
        readonly StatusChip _chip = new StatusChip();
        readonly Button _check, _updateAll;
        readonly VisualElement _details = new VisualElement();
        readonly Toggle _auto;
        readonly DropdownField _frequency;
        static readonly string[] Frequencies = { "When the editor starts", "Once a day" };

        public AgesUpdatesView(AgesCatalog catalog, Func<InstallPlan, InstallJob> run, Func<bool> busy)
        {
            var card = new AgesCard("Updates from GitHub");
            Add(card);
            _catalog = catalog; _run = run; _busy = busy;
            name = "updates-card";

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(_chip);
            _check = new Button(() => { _ = AgesUpdates.CheckNow(); }) { text = "Check for updates", name = "check-updates", tooltip = "Asks GitHub for the newest commit on main and compares it with the commit each installed system is locked to." };
            row.Add(_check);
            _updateAll = new Button(UpdateAll) { name = "update-all", tooltip = "Re-resolves every AGES git package in one Package Manager call so they stay consistent." };
            _updateAll.AddToClassList("ages-primary");
            row.Add(_updateAll);
            card.Add(row);
            card.Add(_details);

            var settings = new VisualElement();
            settings.AddToClassList("ages-row");
            settings.AddToClassList("ages-wrap");
            _auto = new Toggle("Automatically update AGES") { name = "auto-update", value = AgesUpdates.Auto, tooltip = "When on, the editor updates AGES from GitHub on start (never in Play mode or while compiling) and logs one line. Off by default; stored for you only." };
            _auto.RegisterValueChangedCallback(e => AgesUpdates.Auto = e.newValue);
            settings.Add(_auto);
            _frequency = new DropdownField(new List<string>(Frequencies), (int)AgesUpdates.Frequency) { name = "update-frequency", tooltip = "How often the editor checks GitHub by itself." };
            _frequency.style.minWidth = 190;
            _frequency.RegisterValueChangedCallback(e => AgesUpdates.Frequency = Array.IndexOf(Frequencies, e.newValue) == 1 ? UpdateFrequency.Daily : UpdateFrequency.OnEditorStart);
            settings.Add(_frequency);
            card.Add(settings);

            AgesUpdates.Changed += Refresh;
            RegisterCallback<DetachFromPanelEvent>(_ => AgesUpdates.Changed -= Refresh);
            Refresh();
        }

        /// <summary>What the Update all button does.</summary>
        public void UpdateAll()
        {
            var r = AgesUpdates.Report;
            if (r == null || r.AvailableCount == 0) return;
            _run(AgesUpdateChecker.PlanUpdateAll(r));
        }

        public void Refresh()
        {
            var r = AgesUpdates.Report;
            bool busy = _busy();
            _check.SetEnabled(!AgesUpdates.Checking && !busy);
            _updateAll.style.display = DisplayStyle.None;
            _details.Clear();
            _auto.SetValueWithoutNotify(AgesUpdates.Auto);
            _frequency.SetValueWithoutNotify(Frequencies[(int)AgesUpdates.Frequency]);

            if (AgesUpdates.Checking) { _chip.Set(AgesStatus.Busy, "Checking GitHub…"); return; }
            if (r == null) { _chip.Set(AgesStatus.Off, "Not checked yet", "Press Check for updates."); return; }
            switch (r.Status)
            {
                case RemoteStatus.Offline: _chip.Set(AgesStatus.Off, "Offline", r.Message); AddNote("Could not reach GitHub, so nothing was checked. Try again when you are online."); return;
                case RemoteStatus.RateLimited: _chip.Set(AgesStatus.Off, "Check limited", r.Message); AddNote(r.Message); return;
                case RemoteStatus.Failed: _chip.Set(AgesStatus.Off, "Check failed", r.Message); AddNote("The check did not work: " + r.Message); return;
            }
            int n = r.AvailableCount;
            if (n == 0) _chip.Set(AgesStatus.Ok, "Up to date · " + UpdateReport.Short(r.Head), "Every updatable AGES system is on the newest commit of main.");
            else
            {
                _chip.Set(AgesStatus.Warn, $"{n} update{(n == 1 ? "" : "s")} available", "Newest commit on main: " + UpdateReport.Short(r.Head));
                _updateAll.text = $"Update all ({n})";
                _updateAll.style.display = DisplayStyle.Flex;
                _updateAll.SetEnabled(!busy);
                var notes = new Foldout { text = "What changed", value = true, name = "release-notes" };
                foreach (string s in r.Notes.Take(15)) notes.Add(new Label("• " + s));
                if (r.Notes.Count > 15) notes.Add(new Label($"…and {r.Notes.Count - 15} more"));
                if (r.NotesTruncated) notes.Add(new Label("More changes than GitHub's recent list shows."));
                _details.Add(notes);
            }
            foreach (var s in r.Packages.Where(p => p.State == UpdateState.Skipped))
                AddNote($"{_catalog.Find(s.Name)?.displayName ?? s.Name}: skipped, {s.Note}.");
        }

        void AddNote(string text)
        {
            var l = new Label(text);
            l.AddToClassList("ages-muted");
            l.style.whiteSpace = WhiteSpace.Normal;
            _details.Add(l);
        }
    }
}
