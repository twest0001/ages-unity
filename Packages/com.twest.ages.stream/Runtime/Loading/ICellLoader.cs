// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Stream
{
    /// <summary>
    /// The engine side of cell commands. A cell's content is Unloaded, Loaded (in
    /// memory, inactive) or Activated. Operations are never cancelled; every state
    /// change, asked for or not, comes out of <see cref="Poll"/>.
    /// </summary>
    public interface ICellLoader
    {
        void Load(int cell, CellEntry entry);
        void Activate(int cell, CellEntry entry);
        void Deactivate(int cell, CellEntry entry);
        void Unload(int cell, CellEntry entry);
        /// <summary>Appends the state changes since the last call, in order.</summary>
        void Poll(List<AgesStreamCellReport> reports);
        /// <summary>The cell's root object while loaded, else null.</summary>
        GameObject Root(int cell);
        /// <summary>Releases everything this loader loaded (the world is shutting down).</summary>
        void UnloadAll();
    }

    /// <summary>
    /// What a loader knows about each cell. Plain serializable fields, so the world
    /// can carry it across a script reload.
    /// </summary>
    [Serializable]
    public sealed class CellLoaderState
    {
        internal const int Idle = 0, Loading = 1, Unloading = 2;

        [Serializable]
        internal sealed class Cell
        {
            [Tooltip("Index of the cell.")]
            public int cell;
            [Tooltip("Current load state of the cell.")]
            public int state;
            [Tooltip("Operation currently running for the cell.")]
            public int op;
            [Tooltip("Root object of the loaded cell content.")]
            public GameObject root;
            [Tooltip("True once the cell content has been created.")]
            public bool hasContent;
        }

        [Tooltip("only cells that are not idle-and-unloaded")]
        [SerializeField] internal List<Cell> cells = new List<Cell>(); // only cells that are not idle-and-unloaded
        [Tooltip("Indexes of cells reported to the streaming library, kept across a script reload.")]
        [SerializeField] internal List<int> reportCells = new List<int>();
        [Tooltip("States reported for those cells, kept across a script reload.")]
        [SerializeField] internal List<int> reportStates = new List<int>();
        [NonSerialized] Dictionary<int, Cell> _byIndex;

        internal Cell Find(int index)
        {
            if (_byIndex == null)
            {
                _byIndex = new Dictionary<int, Cell>(cells.Count);
                foreach (var c in cells) _byIndex[c.cell] = c;
            }
            return _byIndex.TryGetValue(index, out var found) ? found : null;
        }

        internal Cell Add(int index)
        {
            var c = Find(index);
            if (c != null) return c;
            c = new Cell { cell = index };
            cells.Add(c);
            _byIndex[index] = c;
            return c;
        }

        internal void RemoveAt(int at)
        {
            _byIndex?.Remove(cells[at].cell);
            cells.RemoveAt(at);
        }

        internal void Remove(Cell c)
        {
            int at = cells.IndexOf(c);
            if (at >= 0) RemoveAt(at);
        }

        internal void Report(int cell, int state)
        {
            reportCells.Add(cell);
            reportStates.Add(state);
        }

        internal void Clear()
        {
            cells.Clear();
            reportCells.Clear();
            reportStates.Clear();
            _byIndex = null;
        }
    }

    /// <summary>
    /// The state machine shared by the scene loaders. Each cell's content has one
    /// root object, <see cref="RootName"/>, saved inactive: Loaded = the scene is in
    /// with its root inactive, Activated = the root is active.
    /// </summary>
    public abstract class CellLoaderBase : ICellLoader
    {
        public const string RootName = "__CellRoot";

        protected readonly CellLoaderState State;
        readonly Dictionary<int, CellEntry> _entries = new Dictionary<int, CellEntry>();
        readonly IReadOnlyList<CellEntry> _cells;

        /// <summary>Priority given to new load operations (higher goes first).</summary>
        public int LoadPriority { get; set; }

        protected CellLoaderBase(IReadOnlyList<CellEntry> cells, CellLoaderState state)
        {
            _cells = cells;
            State = state ?? new CellLoaderState();
        }

        /// <summary>False for a cell with nothing to load (its content is in the persistent scene).</summary>
        protected abstract bool HasContent(CellEntry entry);
        /// <summary>Starts the load. False = it can't be loaded.</summary>
        protected abstract bool BeginLoad(int cell, CellEntry entry);
        /// <summary>True once the load is over; `scene` is invalid if it failed.</summary>
        protected abstract bool PollLoad(int cell, CellEntry entry, out Scene scene);
        protected abstract bool BeginUnload(int cell, CellEntry entry, GameObject root);
        protected abstract bool PollUnload(int cell, GameObject root);

        CellEntry Entry(int cell) =>
            _entries.TryGetValue(cell, out var e) ? e : _cells != null && cell < _cells.Count ? _cells[cell] : null;

        public GameObject Root(int cell)
        {
            var c = State.Find(cell);
            return c != null ? c.root : null;
        }

        public void Load(int cell, CellEntry entry)
        {
            _entries[cell] = entry;
            var c = State.Add(cell);
            if (c.op == CellLoaderState.Loading) return;
            if (c.op == CellLoaderState.Unloading)
            {
                State.Report(cell, AgesStreamH.AGES_STREAM_FAILED);
                return;
            }
            if (c.state != AgesStreamH.AGES_STREAM_UNLOADED)
            {
                State.Report(cell, c.state);
                return;
            }
            c.hasContent = HasContent(entry);
            if (!c.hasContent)
            {
                c.state = AgesStreamH.AGES_STREAM_LOADED;
                State.Report(cell, c.state);
                return;
            }
            bool started;
            try { started = BeginLoad(cell, entry); }
            catch (Exception e)
            {
                Debug.LogWarning($"[ages stream] cell {cell} could not start loading: {e.Message}");
                started = false;
            }
            if (started) c.op = CellLoaderState.Loading;
            else Fail(c);
        }

        void Fail(CellLoaderState.Cell c)
        {
            State.Report(c.cell, AgesStreamH.AGES_STREAM_FAILED);
            State.Remove(c);
        }

        public void Activate(int cell, CellEntry entry)
        {
            _entries[cell] = entry;
            var c = State.Find(cell);
            if (c == null || c.state == AgesStreamH.AGES_STREAM_UNLOADED || (c.hasContent && c.root == null))
            {
                // Nothing to activate: the content is gone (or never arrived).
                State.Report(cell, AgesStreamH.AGES_STREAM_UNLOADED);
                if (c != null && c.op == CellLoaderState.Idle) State.Remove(c);
                return;
            }
            try
            {
                if (c.root != null) c.root.SetActive(true);
            }
            catch (Exception e) { Debug.LogException(e); }
            c.state = AgesStreamH.AGES_STREAM_ACTIVATED;
            State.Report(cell, c.state);
        }

        public void Deactivate(int cell, CellEntry entry)
        {
            _entries[cell] = entry;
            var c = State.Find(cell);
            if (c == null || c.state == AgesStreamH.AGES_STREAM_UNLOADED)
            {
                State.Report(cell, AgesStreamH.AGES_STREAM_UNLOADED);
                return;
            }
            if (c.root != null) c.root.SetActive(false);
            c.state = AgesStreamH.AGES_STREAM_LOADED;
            State.Report(cell, c.state);
        }

        public void Unload(int cell, CellEntry entry)
        {
            _entries[cell] = entry;
            var c = State.Find(cell);
            if (c == null || c.state == AgesStreamH.AGES_STREAM_UNLOADED)
            {
                State.Report(cell, AgesStreamH.AGES_STREAM_UNLOADED);
                return;
            }
            if (c.op == CellLoaderState.Unloading) return;
            if (c.state == AgesStreamH.AGES_STREAM_ACTIVATED) Deactivate(cell, entry);
            if (!c.hasContent || c.root == null)
            {
                State.Report(cell, AgesStreamH.AGES_STREAM_UNLOADED);
                State.Remove(c);
                return;
            }
            if (BeginUnload(cell, entry, c.root)) c.op = CellLoaderState.Unloading;
            else
            {
                Debug.LogWarning($"[ages stream] cell {cell} could not be unloaded");
                State.Report(cell, AgesStreamH.AGES_STREAM_FAILED);
            }
        }

        public void Poll(List<AgesStreamCellReport> reports)
        {
            for (int i = 0; i < State.cells.Count; i++)
            {
                var c = State.cells[i];
                if (c.op == CellLoaderState.Loading)
                {
                    var entry = Entry(c.cell);
                    if (entry == null || !PollLoad(c.cell, entry, out var scene)) continue;
                    c.op = CellLoaderState.Idle;
                    if (Adopt(c, scene)) State.Report(c.cell, c.state);
                    else
                    {
                        State.Report(c.cell, AgesStreamH.AGES_STREAM_FAILED);
                        State.RemoveAt(i--);
                    }
                }
                else if (c.op == CellLoaderState.Unloading)
                {
                    if (!PollUnload(c.cell, c.root)) continue;
                    State.Report(c.cell, AgesStreamH.AGES_STREAM_UNLOADED);
                    State.RemoveAt(i--);
                }
                else if (c.hasContent && c.state != AgesStreamH.AGES_STREAM_UNLOADED && c.root == null)
                {
                    // Unloaded by someone else (gameplay, a single-mode scene load).
                    State.Report(c.cell, AgesStreamH.AGES_STREAM_UNLOADED);
                    State.RemoveAt(i--);
                }
            }
            for (int i = 0; i < State.reportCells.Count; i++)
                reports.Add(new AgesStreamCellReport { cell = (uint)State.reportCells[i], state = State.reportStates[i] });
            State.reportCells.Clear();
            State.reportStates.Clear();
        }

        bool Adopt(CellLoaderState.Cell c, Scene scene)
        {
            if (!scene.IsValid() || !scene.isLoaded) return false;
            foreach (var go in scene.GetRootGameObjects())
            {
                if (go.name != RootName) continue;
                if (go.activeSelf)
                {
                    Debug.LogWarning($"[ages stream] {scene.path}: {RootName} was saved active; its content already woke up");
                    go.SetActive(false);
                }
                c.root = go;
                c.state = AgesStreamH.AGES_STREAM_LOADED;
                return true;
            }
            Debug.LogWarning($"[ages stream] {scene.path} has no root object named {RootName}");
            SceneUnloading.Close(scene);
            return false;
        }

        public virtual void UnloadAll()
        {
            for (int i = State.cells.Count - 1; i >= 0; i--)
            {
                var c = State.cells[i];
                if (c.op == CellLoaderState.Loading) Abandon(c.cell, Entry(c.cell));
                else if (c.op == CellLoaderState.Idle && c.root != null)
                {
                    c.root.SetActive(false);
                    BeginUnload(c.cell, Entry(c.cell), c.root);
                }
            }
            State.Clear();
            _entries.Clear();
        }

        /// <summary>A load in flight at shutdown: unload it when it arrives.</summary>
        protected abstract void Abandon(int cell, CellEntry entry);
    }
}
