// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// The Hub's "Available systems" list: every system in the catalog with its state
    /// (installed, not installed, update available), search, a category filter and
    /// Install / Update / Remove buttons. Missing AGES dependencies are added first and
    /// a removal that other systems depend on asks before it also removes them (inline, no dialog).
    /// </summary>
    public sealed class AgesSystemsView : VisualElement
    {
        const string AllCategories = "All categories";
        static readonly string[] Shows = { "All", "Not installed", "Installed", "Updates available" };

        readonly AgesCatalog _catalog;
        readonly Func<Dictionary<string, InstalledPackage>> _readInstalled;
        readonly AgesPackageSource _source;
        readonly string _packagesDir;
        readonly Func<InstallPlan, InstallJob> _run;
        readonly VisualElement _banner = new VisualElement();
        readonly VisualElement _list = new VisualElement();
        readonly Label _summary = new Label();

        Dictionary<string, InstalledPackage> _installed = new Dictionary<string, InstalledPackage>();
        string _search = "", _category = AllCategories, _show = Shows[0];
        string _signature = "";
        string _confirmName;            // row showing the "also remove" prompt
        string _message;                // one-shot result text (success of the previous install)
        InstallJob _lastJob;

        // Setup state of the installed systems: package -> names of the open steps (empty: ready). Re-read every 2 s.
        Dictionary<string, List<AgesSetupStep>> _setup = new Dictionary<string, List<AgesSetupStep>>();
        double _setupCheckedAt = -10;
        AgesSetupResult _lastSetup;
        string _setupMessage;
        Button _setupAll, _setupUndo;
        Label _setupLabel;

        /// <summary>For tests and screenshots: a job that stands in for the running one.</summary>
        public InstallJob JobOverride;

        readonly AgesUpdatesView _updates;

        public AgesSystemsView(AgesCatalog catalog, Func<Dictionary<string, InstalledPackage>> readInstalled, AgesPackageSource source,
            string packagesDir, Func<InstallPlan, InstallJob> run = null)
        {
            _catalog = catalog;
            _readInstalled = readInstalled;
            _source = source;
            _packagesDir = packagesDir;
            _run = run ?? (plan => AgesInstallRunner.Start(catalog, plan));

            _updates = new AgesUpdatesView(catalog, plan => { Run(plan); return null; }, () => Busy);
            Add(_updates);
            var toolbar = new VisualElement();
            toolbar.AddToClassList("ages-sys__toolbar");
            var search = new ToolbarSearchField { tooltip = "Search systems by name, package id or description." };
            search.style.minWidth = 160;
            search.style.flexGrow = 1;
            search.RegisterValueChangedCallback(e => { _search = e.newValue ?? ""; Rebuild(); });
            toolbar.Add(search);
            var cats = new List<string> { AllCategories };
            cats.AddRange(catalog.Categories);
            var catField = new DropdownField(cats, 0) { tooltip = "Show one category." };
            catField.RegisterValueChangedCallback(e => { _category = e.newValue; Rebuild(); });
            catField.style.minWidth = 140;
            toolbar.Add(catField);
            var showField = new DropdownField(new List<string>(Shows), 0) { tooltip = "Filter by install state." };
            showField.RegisterValueChangedCallback(e => { _show = e.newValue; Rebuild(); });
            showField.style.minWidth = 130;
            toolbar.Add(showField);
            Add(toolbar);

            _summary.AddToClassList("ages-muted");
            _summary.style.marginBottom = 4;
            Add(_summary);
            Add(SetupStrip());
            Add(_banner);
            Add(_list);

            AgesInstallRunner.Changed += OnJobChanged;
            AgesUpdates.Changed += OnJobChanged;
            RegisterCallback<DetachFromPanelEvent>(_ => { AgesInstallRunner.Changed -= OnJobChanged; AgesUpdates.Changed -= OnJobChanged; });
            _message = AgesInstallRunner.TakeLastResult();
            Rebuild(true);
        }

        void OnJobChanged() { _signature = null; Refresh(); }

        InstallJob Job => JobOverride ?? AgesInstallRunner.Current;
        bool Busy => Job != null && Job.Status == InstallJob.State.Running;

        /// <summary>Re-reads what is installed; rebuilds the list only when something changed.</summary>
        public void Refresh()
        {
            var installed = _readInstalled();
            var job = Job;
            ReadSetup(installed);
            string sig = string.Join(",", installed.OrderBy(k => k.Key).Select(k => k.Key + k.Value.Version)) + "|" + (job?.Status.ToString() ?? "-") + "|" + (job != null ? job.Description : "") + "|" + SetupSignature();
            if (sig == _signature) { UpdateBusyText(); return; }
            Rebuild(true);
        }

        void Rebuild(bool reread = false)
        {
            if (reread || _installed.Count == 0) _installed = _readInstalled();
            var job = Job;
            ReadSetup(_installed, reread);
            _signature = string.Join(",", _installed.OrderBy(k => k.Key).Select(k => k.Key + k.Value.Version)) + "|" + (job?.Status.ToString() ?? "-") + "|" + (job != null ? job.Description : "") + "|" + SetupSignature();
            BuildBanner();
            _list.Clear();

            var entries = _catalog.Entries.Where(e => !e.IsCore).ToList();
            int installedCount = entries.Count(e => _installed.ContainsKey(e.name));
            int updates = entries.Count(e => _installed.TryGetValue(e.name, out var i) && (AgesInstaller.UpdateAvailable(i.Version, e.version) || GitUpdate(e.name)));
            _summary.text = $"{installedCount} of {entries.Count} systems installed" + (updates > 0 ? $", {updates} update{(updates == 1 ? "" : "s")} available" : "")
                + $" · new systems are added from: {_source.Describe()}";

            bool any = false;
            foreach (string category in _catalog.Categories)
            {
                if (_category != AllCategories && category != _category) continue;
                var inCategory = entries.Where(e => e.category == category).ToList();
                var shown = inCategory.Where(Matches).ToList();
                if (shown.Count == 0) continue;
                any = true;
                _list.Add(CategoryHeader(category, inCategory));
                foreach (var e in shown) _list.Add(Row(e));
            }
            if (!any)
            {
                var empty = new Label("No system matches. Clear the search or the filters.");
                empty.AddToClassList("ages-empty");
                _list.Add(empty);
            }
            UpdateSetupStrip();
        }

        bool Matches(CatalogEntry e)
        {
            _installed.TryGetValue(e.name, out var inst);
            bool update = inst != null && (AgesInstaller.UpdateAvailable(inst.Version, e.version) || GitUpdate(e.name));
            if (_show == "Not installed" && inst != null) return false;
            if (_show == "Installed" && inst == null) return false;
            if (_show == "Updates available" && !update) return false;
            if (string.IsNullOrEmpty(_search)) return true;
            return e.displayName.IndexOf(_search, StringComparison.OrdinalIgnoreCase) >= 0
                || e.name.IndexOf(_search, StringComparison.OrdinalIgnoreCase) >= 0
                || e.description.IndexOf(_search, StringComparison.OrdinalIgnoreCase) >= 0;
        }

        // ---- banner: running job, last error, last result ----

        Label _busyText;
        void BuildBanner()
        {
            _banner.Clear();
            _busyText = null;
            var job = Job;
            if (job == null)
            {
                if (!string.IsNullOrEmpty(_message)) _banner.Add(Banner(AgesStatus.Ok, _message, null));
                return;
            }
            if (job.Status == InstallJob.State.Running)
            {
                var row = Banner(AgesStatus.Busy, "", null);
                _busyText = row.Q<Label>("banner-text");
                UpdateBusyText();
                _banner.Add(row);
            }
            else if (job.Status == InstallJob.State.Failed)
            {
                var row = Banner(AgesStatus.Error, job.Error, () => { AgesInstallRunner.Dismiss(); JobOverride = null; _signature = null; Refresh(); });
                row.Q<Label>("banner-text").AddToClassList("ages-sys__error");
                if (!string.IsNullOrEmpty(job.RawError) && job.RawError != job.Error)
                    row.Insert(row.childCount - 1, new Button(() => GUIUtility.systemCopyBuffer = job.RawError) { text = "Copy details" });
                _banner.Add(row);
            }
            else if (job.Status == InstallJob.State.Succeeded && job == _lastJob)
                _banner.Add(Banner(AgesStatus.Ok, job.Description.Replace("Installing", "Installed").Replace("Updating", "Updated").Replace("Removing", "Removed") + ".", null));
            _lastJob = job;
        }

        void UpdateBusyText()
        {
            var job = Job;
            if (_busyText == null || job == null) return;
            double secs = Math.Max(0, EditorApplication.timeSinceStartup - job.StartedAt);
            _busyText.text = $"{job.Description}… {secs:0} s. Unity downloads and compiles the packages; the editor reloads when it finishes. Progress is also in the background tasks list.";
        }

        static VisualElement Banner(AgesStatus status, string text, Action dismiss)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-card");
            row.AddToClassList("ages-sys__banner");
            row.Add(new StatusChip(status, status == AgesStatus.Busy ? "Working" : status == AgesStatus.Error ? "Failed" : "Done"));
            row.Add(new Label(text) { name = "banner-text" });
            if (dismiss != null) row.Add(new Button(dismiss) { text = "Dismiss" });
            return row;
        }

        // ---- rows ----

        VisualElement CategoryHeader(string category, List<CatalogEntry> inCategory)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-sys__category");
            row.Add(new Label(category) { name = "category-" + category });
            row[0].AddToClassList("ages-sys__category-name");
            var missing = inCategory.Where(e => !_installed.ContainsKey(e.name)).Select(e => e.name).ToList();
            if (missing.Count > 0)
            {
                var all = new Button(() => Run(AgesInstaller.PlanInstall(_catalog, missing, _installed, _source, _packagesDir)))
                { text = $"Install all ({missing.Count})", tooltip = $"Install every {category} system that is not installed yet, with what they need." };
                all.SetEnabled(!Busy);
                row.Add(all);
            }
            return row;
        }

        VisualElement Row(CatalogEntry e)
        {
            _installed.TryGetValue(e.name, out var inst);
            bool catalogUpdate = inst != null && AgesInstaller.UpdateAvailable(inst.Version, e.version);
            bool update = catalogUpdate || (inst != null && GitUpdate(e.name));

            var card = new AgesCard();
            card.name = "system-" + e.name;
            var row = new VisualElement();
            row.AddToClassList("ages-sys__row");
            var main = new VisualElement();
            main.AddToClassList("ages-sys__main");

            var top = new VisualElement();
            top.AddToClassList("ages-row");
            var name = new Label(e.displayName);
            name.AddToClassList("ages-hub__system-name");
            top.Add(name);
            var id = new Label(e.name);
            id.AddToClassList("ages-muted");
            id.style.marginLeft = 8;
            top.Add(id);
            main.Add(top);
            var desc = new Label(e.description + ".");
            desc.AddToClassList("ages-sys__desc");
            main.Add(desc);

            var missingDeps = e.dependencies.Where(d => !_installed.ContainsKey(d)).ToList();
            var needs = e.dependencies.Where(d => !AgesInstaller.IsProtected(d)).ToList();
            if (needs.Count > 0)
            {
                string D(string d) => (_catalog.Find(d)?.displayName ?? d) + (_installed.ContainsKey(d) ? "" : " (not installed)");
                var l = new Label("Needs " + string.Join(", ", needs.Select(D)));
                l.AddToClassList("ages-sys__needs");
                l.AddToClassList("ages-muted");
                main.Add(l);
            }
            if (!string.IsNullOrEmpty(e.gettingStarted))
            {
                var started = new Foldout { text = "Getting started", value = false, name = "getting-started-" + e.name };
                started.AddToClassList("ages-sys__started");
                var steps = new Label(e.gettingStarted);
                steps.AddToClassList("ages-sys__desc");
                steps.style.whiteSpace = WhiteSpace.Normal;
                started.Add(steps);
                if (!string.IsNullOrEmpty(e.docsUrl))
                    started.Add(new Button(() => Application.OpenURL(e.docsUrl)) { text = "Open the package docs", name = "docs-" + e.name, tooltip = e.docsUrl });
                main.Add(started);
            }
            row.Add(main);

            var actions = new VisualElement();
            actions.AddToClassList("ages-sys__actions");
            var chip = new StatusChip();
            if (inst == null) chip.Set(AgesStatus.Off, "Not installed");
            else if (update && !catalogUpdate) chip.Set(AgesStatus.Warn, "Update available", "A newer commit of main is on GitHub: " + UpdateReport.Short(AgesUpdates.Report?.Head) + ". Use Update all in the Updates card.");
            else if (update) chip.Set(AgesStatus.Warn, $"Update {inst.Version} → {e.version}", $"Installed {inst.Version}; this project's catalog has {e.version}.");
            else chip.Set(AgesStatus.Ok, "Installed " + inst.Version);
            chip.style.minWidth = 96;
            actions.Add(chip);
            if (inst != null) AddSetup(actions, e);

            if (inst == null)
            {
                var b = new Button(() => Run(AgesInstaller.PlanInstall(_catalog, new[] { e.name }, _installed, _source, _packagesDir)))
                { text = "Install", tooltip = missingDeps.Count > 0 ? "Also installs: " + string.Join(", ", missingDeps.Select(d => _catalog.Find(d)?.displayName ?? d)) : "Install " + e.displayName };
                b.AddToClassList("ages-primary");
                b.SetEnabled(!Busy);
                actions.Add(b);
            }
            else
            {
                if (AgesSamples.Available(e, inst))
                {
                    var s = new Button(() => { _message = AgesSamples.Import(e, inst); Rebuild(); })
                    { text = "Samples", name = "samples-" + e.name, tooltip = "Import the " + e.displayName + " sample scene into the project and open it." };
                    s.SetEnabled(!Busy);
                    actions.Add(s);
                }
                if (catalogUpdate)
                {
                    var u = new Button(() => Run(AgesInstaller.PlanInstall(_catalog, new[] { e.name }, _installed, _source, _packagesDir, reinstall: true)))
                    { text = "Update", tooltip = $"Install {e.version} from the same source as core." };
                    u.AddToClassList("ages-primary");
                    u.SetEnabled(!Busy);
                    actions.Add(u);
                }
                if (!AgesInstaller.IsProtected(e.name))
                {
                    var r = new Button(() => BeginRemove(e)) { text = "Remove", tooltip = "Remove " + e.displayName + " from this project." };
                    var probe = AgesInstaller.PlanRemove(_catalog, e.name, _installed, false);
                    if (!probe.Ok) r.tooltip = probe.Error;
                    r.SetEnabled(!Busy && probe.Ok);
                    actions.Add(r);
                }
            }
            row.Add(actions);
            card.Add(row);

            if (_confirmName == e.name) card.Add(ConfirmRemove(e));
            return card;
        }

        void BeginRemove(CatalogEntry e)
        {
            var dependents = AgesInstaller.Dependents(_catalog, _installed, e.name);
            if (dependents.Count == 0) { Run(AgesInstaller.PlanRemove(_catalog, e.name, _installed, false)); return; }
            _confirmName = e.name;
            Rebuild();
        }

        VisualElement ConfirmRemove(CatalogEntry e)
        {
            var dependents = AgesInstaller.Dependents(_catalog, _installed, e.name);
            string N(string n) => _catalog.Find(n)?.displayName ?? n;
            var box = new VisualElement();
            box.AddToClassList("ages-sys__confirm");
            var text = new Label($"{string.Join(", ", dependents.Select(N))} {(dependents.Count == 1 ? "needs" : "need")} {e.displayName}. Removing it breaks {(dependents.Count == 1 ? "that system" : "those systems")}, so they are removed too.");
            text.AddToClassList("ages-sys__confirm");
            box.Add(text);
            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            var all = new Button(() => { _confirmName = null; Run(AgesInstaller.PlanRemove(_catalog, e.name, _installed, true)); }) { text = $"Remove all {dependents.Count + 1}" };
            all.AddToClassList("ages-confirm");
            buttons.Add(all);
            var cancel = new Button(() => { _confirmName = null; Rebuild(); }) { text = "Cancel" };
            cancel.style.marginLeft = 4;
            buttons.Add(cancel);
            box.Add(buttons);
            return box;
        }


        // ---- setup: a Ready / Needs setup chip per installed system and a Set up button ----

        void ReadSetup(Dictionary<string, InstalledPackage> installed, bool force = false)
        {
            double now = EditorApplication.timeSinceStartup;
            if (!force && now - _setupCheckedAt < 2) return;
            _setupCheckedAt = now;
            var next = new Dictionary<string, List<AgesSetupStep>>();
            foreach (var e in _catalog.Entries)
                if (!e.IsCore && installed.ContainsKey(e.name))
                    next[e.name] = AgesSetups.Pending(e.name);
            _setup = next;
        }

        string SetupSignature() => string.Join(",", _setup.Where(k => k.Value.Count > 0).OrderBy(k => k.Key).Select(k => k.Key + k.Value.Count)) + "|" + _setupMessage;

        int PendingSystems => _setup.Count(k => k.Value.Count > 0);

        VisualElement SetupStrip()
        {
            var strip = new VisualElement { name = "setup-strip" };
            strip.AddToClassList("ages-row");
            strip.style.marginBottom = 4;
            _setupAll = new Button(() => RunSetup(_setup.Where(k => k.Value.Count > 0).Select(k => k.Key).ToList())) { name = "setup-all", text = "Set up all installed" };
            _setupAll.AddToClassList("ages-primary");
            strip.Add(_setupAll);
            _setupUndo = new Button(UndoSetup) { name = "setup-undo", text = "Undo", tooltip = "Take back the last setup: scene objects, renderer features, settings and the assets it created." };
            _setupUndo.style.marginLeft = 4;
            strip.Add(_setupUndo);
            _setupLabel = new Label();
            _setupLabel.AddToClassList("ages-muted");
            _setupLabel.style.marginLeft = 8;
            strip.Add(_setupLabel);
            return strip;
        }

        void UpdateSetupStrip()
        {
            if (_setupAll == null) return;
            int n = PendingSystems;
            _setupAll.SetEnabled(n > 0 && !Busy);
            _setupAll.tooltip = n > 0 ? $"Set up {n} installed system{(n == 1 ? "" : "s")} in one go (one Undo step)." : "Every installed system is ready.";
            _setupUndo.style.display = _lastSetup != null && _lastSetup.Changed ? DisplayStyle.Flex : DisplayStyle.None;
            _setupLabel.text = !string.IsNullOrEmpty(_setupMessage) ? _setupMessage : n > 0 ? $"{n} installed system{(n == 1 ? " needs" : "s need")} setup." : "All installed systems are ready.";
        }

        void AddSetup(VisualElement actions, CatalogEntry e)
        {
            _setup.TryGetValue(e.name, out var pending);
            pending ??= new List<AgesSetupStep>();
            var chip = new StatusChip { name = "setup-chip-" + e.name };
            if (pending.Count == 0)
                chip.Set(AgesStatus.Ok, "Ready", AgesSetups.HasSetup(e.name) ? "Everything this system needs is set up." : "Nothing to set up for this system.");
            else
                chip.Set(AgesStatus.Warn, "Needs setup", string.Join("\n", pending.Select(p => "• " + p.Name + ": " + p.Detail)));
            chip.style.minWidth = 96;
            actions.Add(chip);
            if (pending.Count == 0) return;
            var b = new Button(() => RunSetup(new List<string> { e.name })) { name = "setup-" + e.name, text = "Set up", tooltip = string.Join("\n", pending.Select(p => "• " + p.Name)) };
            b.AddToClassList("ages-primary");
            b.SetEnabled(!Busy);
            actions.Add(b);
        }

        void RunSetup(List<string> packages)
        {
            if (packages.Count == 0) return;
            var result = AgesSetups.Run(packages);
            _lastSetup = result;
            _setupMessage = result.Errors.Count > 0
                ? $"Set up finished with {result.Errors.Count} error{(result.Errors.Count == 1 ? "" : "s")}: {result.Errors[0]}"
                : result.Changed ? $"Set up {packages.Count} system{(packages.Count == 1 ? "" : "s")}: {result.Applied.Count} step{(result.Applied.Count == 1 ? "" : "s")} done." : "Nothing to do.";
            _signature = null;
            Rebuild(true);
        }

        void UndoSetup()
        {
            AgesSetups.Undo(_lastSetup);
            _lastSetup = null;
            _setupMessage = "Setup undone.";
            _signature = null;
            Rebuild(true);
        }

        bool GitUpdate(string package) => AgesUpdates.Report?.Find(package)?.State == UpdateState.Available;

        void Run(InstallPlan plan)
        {
            _message = null;
            _confirmName = null;
            var job = _run(plan);
            if (job != null) _lastJob = job;
            _signature = null;
            Refresh();
        }

        /// <summary>Sets the search text and the category / state filters (screenshots and tests).</summary>
        public void SetFilter(string search, string category = null, string show = null)
        {
            _search = search ?? "";
            if (!string.IsNullOrEmpty(category)) _category = category;
            if (!string.IsNullOrEmpty(show)) _show = show;
            Rebuild();
        }

        /// <summary>Opens the "also remove" prompt of an installed system, as its Remove button does.</summary>
        public void ShowRemoveConfirm(string package)
        {
            var e = _catalog.Find(package);
            if (e != null) BeginRemove(e);
        }

        /// <summary>Test hook: the names currently listed, in order.</summary>
        public IEnumerable<string> VisibleNames => _list.Query<VisualElement>().Where(v => v.name != null && v.name.StartsWith("system-")).ToList().Select(v => v.name.Substring(7));
    }
}
