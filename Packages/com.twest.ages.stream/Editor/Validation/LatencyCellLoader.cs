// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Stream.Editor.Validation
{
    /// <summary>
    /// The edit-mode scene loader with a repeatable load latency of 1 to 3 ticks.
    /// Loads and unloads are carried out when they fall due (in Play mode they are
    /// asynchronous); activation runs at once, so the executor's time includes it.
    /// </summary>
    internal sealed class LatencyCellLoader : ICellLoader
    {
        readonly ICellLoader _inner;
        readonly List<(int due, int cell, CellEntry entry, bool load)> _waiting = new List<(int, int, CellEntry, bool)>();
        int _tick;

        public int Loads { get; private set; }

        public LatencyCellLoader(ICellLoader inner) => _inner = inner;

        void Queue(int cell, CellEntry entry, bool load) =>
            _waiting.Add((_tick + 1 + (int)(entry.key % 3), cell, entry, load));

        public void Load(int cell, CellEntry entry)
        {
            Loads++;
            Queue(cell, entry, true);
        }

        public void Unload(int cell, CellEntry entry) => Queue(cell, entry, false);
        public void Activate(int cell, CellEntry entry) => _inner.Activate(cell, entry);
        public void Deactivate(int cell, CellEntry entry) => _inner.Deactivate(cell, entry);
        public GameObject Root(int cell) => _inner.Root(cell);

        public void Poll(List<AgesStreamCellReport> reports)
        {
            _tick++;
            for (int i = 0; i < _waiting.Count; i++)
            {
                var w = _waiting[i];
                if (w.due > _tick) continue;
                if (w.load) _inner.Load(w.cell, w.entry);
                else _inner.Unload(w.cell, w.entry);
                _waiting.RemoveAt(i--);
            }
            _inner.Poll(reports);
        }

        public void UnloadAll()
        {
            _waiting.Clear();
            _inner.UnloadAll();
        }
    }
}
