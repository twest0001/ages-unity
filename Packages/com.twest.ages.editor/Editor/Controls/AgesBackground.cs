// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using UnityEditor;
using Debug = UnityEngine.Debug;

namespace Ages.EditorKit
{
    /// <summary>
    /// The one place automatic editor work is scheduled, so a batch edit (ticking Static on a hundred objects,
    /// importing a folder of models) never blocks the editor. Every automatic hook adds small work items to an
    /// <see cref="AgesWorkQueue"/>. The queue waits until edits stop, drops duplicates, runs a few milliseconds per
    /// editor update, writes assets inside one Start/StopAssetEditing pair per slice, and shows a Background Tasks
    /// entry that can be cancelled. The switch is Project Settings > AGES > Automatic background builds.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesBackground
    {
        /// <summary>Seconds without a new edit before queued work starts.</summary>
        public const double QuietSeconds = 1.0;
        /// <summary>Main-thread milliseconds one editor update may spend on queued work.</summary>
        public const double BudgetMs = 4.0;

        static readonly List<(string name, Func<int> run)> s_Builders = new List<(string, Func<int>)>();

        /// <summary>True (default) when queued builds start on their own. Saved in ProjectSettings/AgesSetup.asset.</summary>
        public static bool Enabled
        {
            get => AgesSetupSettings.instance.automaticBackgroundBuilds;
            set
            {
                AgesSetupSettings.instance.automaticBackgroundBuilds = value;
                AgesSetupSettings.instance.Persist();
            }
        }

        /// <summary>
        /// Registers what "Build now" does for a system: look for everything out of date and build it, returning
        /// how many things were built. Registering the same name again replaces the earlier entry.
        /// </summary>
        public static void RegisterBuilder(string name, Func<int> buildNow)
        {
            s_Builders.RemoveAll(b => b.name == name);
            s_Builders.Add((name, buildNow));
        }

        public static IReadOnlyList<string> BuilderNames()
        {
            var names = new List<string>();
            foreach (var b in s_Builders) names.Add(b.name);
            return names;
        }

        /// <summary>Runs every registered builder now, blocking, with a progress bar. Returns the number of things built.</summary>
        public static int BuildNow()
        {
            int built = 0;
            foreach (var (name, run) in s_Builders.ToArray())
            {
                try { built += run(); }
                catch (Exception e) { Debug.LogError($"[ages] Build now: '{name}' failed: {e.Message}"); }
            }
            return built;
        }

        /// <summary>True while the editor should leave queued work alone.</summary>
        internal static bool EditorBusy =>
            EditorApplication.isCompiling || EditorApplication.isUpdating || EditorApplication.isPlayingOrWillChangePlaymode;
    }

    /// <summary>
    /// A debounced, de-duplicated, time-sliced queue of small work items. Add items as edits are reported; the work runs
    /// after <see cref="AgesBackground.QuietSeconds"/> without a new edit, at most <see cref="AgesBackground.BudgetMs"/>
    /// per editor update. Work items must be short; split anything big into several items.
    /// </summary>
    public sealed class AgesWorkQueue
    {
        readonly string _title;
        readonly double _quiet;
        readonly double _budgetMs;
        readonly Dictionary<string, Action> _items = new Dictionary<string, Action>();
        readonly Queue<string> _order = new Queue<string>();
        double _due;
        int _progress = -1;
        int _done, _total;
        bool _hooked, _cancel;

        /// <summary>Called around each time slice and around a whole <see cref="RunAll"/>, for example to group Undo steps.</summary>
        public Func<IDisposable> SliceScope;
        /// <summary>True (default): each slice runs between StartAssetEditing and StopAssetEditing. Turn off for items that must see the imported asset at once.</summary>
        public bool BatchAssetEditing = true;
        /// <summary>True (default): work waits while "Automatic background builds" is off. Repairs the project needs set this to false.</summary>
        public bool RespectSwitch = true;
        /// <summary>Raised when the queue becomes empty after running (not when cancelled).</summary>
        public event Action Finished;

        public AgesWorkQueue(string title, double quietSeconds = AgesBackground.QuietSeconds, double budgetMs = AgesBackground.BudgetMs)
        {
            _title = title;
            _quiet = quietSeconds;
            _budgetMs = budgetMs;
            AssemblyReloadEvents.beforeAssemblyReload += Cancel; // the queue does not survive a script reload
        }

        public int Count => _items.Count;
        public bool Busy => _items.Count > 0 || _progress >= 0;
        /// <summary>Time slices run so far (for tests and timing reports).</summary>
        public int Slices { get; private set; }

        /// <summary>Queues an item. A key that is already queued is not added twice. Returns true when it was new.</summary>
        public bool Add(string key, Action work)
        {
            bool added = _items.TryAdd(key, work);
            if (added) _order.Enqueue(key);
            if (_progress < 0) _due = EditorApplication.timeSinceStartup + _quiet; // a running batch is not delayed again
            Hook();
            return added;
        }

        /// <summary>Restarts the quiet period, for edits that do not queue anything yet.</summary>
        public void Touch()
        {
            if (_progress < 0) _due = EditorApplication.timeSinceStartup + _quiet;
        }

        public void Cancel()
        {
            _items.Clear();
            _order.Clear();
            EndProgress(Progress.Status.Canceled);
            Unhook();
        }

        void Hook()
        {
            if (_hooked) return;
            _hooked = true;
            EditorApplication.update += Update;
        }

        void Unhook()
        {
            if (!_hooked) return;
            _hooked = false;
            EditorApplication.update -= Update;
        }

        void Update()
        {
            if (_items.Count == 0) { EndProgress(Progress.Status.Succeeded); Unhook(); return; }
            if ((RespectSwitch && !AgesBackground.Enabled) || AgesBackground.EditorBusy) return;
            if (_progress < 0 && EditorApplication.timeSinceStartup < _due) return;
            Step(_budgetMs);
        }

        /// <summary>Runs one time slice now, ignoring the quiet period and the on/off switch. Returns the items run.</summary>
        public int Step(double budgetMs)
        {
            if (_items.Count == 0) { EndProgress(Progress.Status.Succeeded); return 0; }
            if (_progress < 0) StartProgress();
            ++Slices;
            int ran = Run(budgetMs);
            Report();
            if (_cancel) { Cancel(); return ran; }
            if (_items.Count == 0)
            {
                EndProgress(Progress.Status.Succeeded);
                Unhook();
                Finished?.Invoke();
            }
            return ran;
        }

        /// <summary>Runs everything now (Build now, tests, batch mode), in one asset-editing batch. Returns the items run.</summary>
        public int RunAll()
        {
            int ran = 0;
            if (_items.Count == 0) return 0;
            StartProgress();
            ++Slices;
            using (SliceScope?.Invoke())
            {
                if (BatchAssetEditing) AssetDatabase.StartAssetEditing();
                try
                {
                    while (_items.Count > 0 && !_cancel)
                    {
                        ran += Run(double.MaxValue, 64, false);
                        Report();
                    }
                }
                finally { if (BatchAssetEditing) AssetDatabase.StopAssetEditing(); }
            }
            bool cancelled = _cancel;
            if (cancelled) Cancel(); else { EndProgress(Progress.Status.Succeeded); Unhook(); Finished?.Invoke(); }
            return ran;
        }

        int Run(double budgetMs, int maxItems = int.MaxValue, bool scope = true)
        {
            var clock = Stopwatch.StartNew();
            int ran = 0;
            IDisposable group = scope ? SliceScope?.Invoke() : null;
            bool editing = scope && BatchAssetEditing;
            if (editing) AssetDatabase.StartAssetEditing();
            try
            {
                while (_order.Count > 0 && ran < maxItems && !_cancel)
                {
                    string key = _order.Dequeue();
                    if (!_items.Remove(key, out var work)) continue;
                    try { work(); }
                    catch (Exception e) { Debug.LogException(e); }
                    ++_done;
                    ++ran;
                    if (clock.Elapsed.TotalMilliseconds >= budgetMs) break;
                }
            }
            finally
            {
                if (editing) AssetDatabase.StopAssetEditing();
                group?.Dispose();
            }
            return ran;
        }

        void StartProgress()
        {
            _cancel = false;
            _done = 0;
            _progress = Progress.Start(_title);
            Progress.RegisterCancelCallback(_progress, () => { _cancel = true; return true; });
        }

        void Report()
        {
            _total = _done + _items.Count;
            if (_progress >= 0) Progress.Report(_progress, _done, Math.Max(1, _total), $"{_done} of {_total}");
        }

        void EndProgress(Progress.Status status)
        {
            if (_progress < 0) return;
            Progress.Finish(_progress, status);
            _progress = -1;
            _cancel = false;
        }
    }
}
