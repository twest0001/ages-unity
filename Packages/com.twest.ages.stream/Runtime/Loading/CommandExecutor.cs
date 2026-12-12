// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using Unity.Collections;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace Ages.Stream
{
    /// <summary>A command waiting for budget. Serializable so it survives a script reload.</summary>
    [Serializable]
    public struct QueuedCommand
    {
        [Tooltip("Operation the command performs, as a library code.")]
        public uint op;
        [Tooltip("Index of the cell the command applies to.")]
        public int index;
        [Tooltip("Option flags of the command.")]
        public uint flags;
    }

    [Serializable]
    public struct ExecutorStats
    {
        [Tooltip("Milliseconds spent executing commands in the last frame.")]
        public float milliseconds;
        [Tooltip("Number of commands executed in the last frame.")]
        public int executed;
        [Tooltip("Number of cell activations in the last frame.")]
        public int activations;
        [Tooltip("Number of commands held back by the budget in the last frame.")]
        public int deferred;
        /// <summary>True if a blocking command ran, so the budget did not apply to it.</summary>
        [Tooltip("True if a blocking command ran, so the budget did not apply to it.")]
        public bool blocking;
    }

    /// <summary>
    /// Runs the library's commands against a loader. Unloads, deactivations, load
    /// starts and proxy hides are cheap and always run. Activations and proxy shows
    /// wait for the next frame when they would not fit in what is left of the frame's
    /// budget (they stay pending in the library); at least one runs per frame. Whether
    /// one fits is judged by its expected cost: the cell's last measured activation,
    /// else a running average of activations (or of proxy shows). Blocking commands,
    /// and a show that replaces a cell hidden in the same batch, never wait.
    /// </summary>
    public sealed class CommandExecutor
    {
        public float budgetMilliseconds = 2f;
        public ExecutorStats Stats;

        readonly IReadOnlyList<CellEntry> _cells;
        readonly ICellLoader _loader;
        readonly ProxyRegistry _proxies;
        readonly List<QueuedCommand> _queue;
        readonly HashSet<int> _hidden = new HashSet<int>();
        readonly Stopwatch _clock = new Stopwatch();

        // Measured costs in milliseconds; 0 means not measured yet.
        const double AverageWeight = 0.25;
        double[] _cellCost = new double[0];
        double _activationAverage, _showAverage;

        public CommandExecutor(IReadOnlyList<CellEntry> cells, ICellLoader loader, ProxyRegistry proxies = null,
                               List<QueuedCommand> queue = null)
        {
            _cells = cells;
            _loader = loader;
            _proxies = proxies;
            _queue = queue ?? new List<QueuedCommand>();
        }

        public int Waiting => _queue.Count;

        public void Execute(NativeArray<AgesStreamCommand> commands, int count)
        {
            Stats = default;
            _hidden.Clear();
            _clock.Restart();
            for (int i = 0; i < count; i++)
            {
                var command = commands[i];
                var c = new QueuedCommand { op = command.op, index = (int)command.index, flags = command.flags };
                bool blocking = (c.flags & AgesStreamH.AGES_STREAM_CMD_BLOCKING) != 0;
                switch (c.op)
                {
                    case AgesStreamH.AGES_STREAM_OP_ACTIVATE:
                        if (blocking) Run(c);
                        else _queue.Add(c);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_PROXY_SHOW:
                        if (blocking || (_proxies != null && _hidden.Contains(_proxies.SourceCell(c.index)))) Run(c);
                        else _queue.Add(c);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_DEACTIVATE:
                    case AgesStreamH.AGES_STREAM_OP_UNLOAD:
                        Drop(c.index);
                        _hidden.Add(c.index);
                        Run(c);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_PROXY_HIDE:
                    case AgesStreamH.AGES_STREAM_OP_PROXY_WARMUP:
                        CancelShow(c.index);
                        Run(c);
                        break;
                    default:
                        Run(c);
                        break;
                }
                if (blocking) Stats.blocking = true;
            }

            int ran = 0, next = 0;
            while (next < _queue.Count &&
                   (ran == 0 || _clock.Elapsed.TotalMilliseconds + Expected(_queue[next]) <= budgetMilliseconds))
            {
                RunMeasured(_queue[next++]);
                ran++;
            }
            _queue.RemoveRange(0, next);
            Stats.deferred = _queue.Count;
            Stats.milliseconds = (float)_clock.Elapsed.TotalMilliseconds;
        }

        double Expected(in QueuedCommand c)
        {
            if (c.op != AgesStreamH.AGES_STREAM_OP_ACTIVATE) return _showAverage;
            return c.index >= 0 && c.index < _cellCost.Length && _cellCost[c.index] > 0 ? _cellCost[c.index] : _activationAverage;
        }

        static double Average(double average, double sample) =>
            average > 0 ? average + (sample - average) * AverageWeight : sample;

        void RunMeasured(in QueuedCommand c)
        {
            double start = _clock.Elapsed.TotalMilliseconds;
            Run(c);
            double cost = _clock.Elapsed.TotalMilliseconds - start;
            if (c.op != AgesStreamH.AGES_STREAM_OP_ACTIVATE)
            {
                _showAverage = Average(_showAverage, cost);
                return;
            }
            _activationAverage = Average(_activationAverage, cost);
            if (c.index < 0) return;
            if (c.index >= _cellCost.Length) Array.Resize(ref _cellCost, Math.Max(c.index + 1, _cells.Count));
            _cellCost[c.index] = cost;
        }

        // A cell going away takes its waiting activation and its proxies' shows with it.
        void Drop(int cell)
        {
            for (int i = _queue.Count - 1; i >= 0; i--)
            {
                var q = _queue[i];
                bool same = q.op == AgesStreamH.AGES_STREAM_OP_ACTIVATE
                    ? q.index == cell
                    : _proxies != null && _proxies.ProxyCell(q.index) == cell;
                if (same) _queue.RemoveAt(i);
            }
        }

        void CancelShow(int proxy)
        {
            for (int i = _queue.Count - 1; i >= 0; i--)
                if (_queue[i].op == AgesStreamH.AGES_STREAM_OP_PROXY_SHOW && _queue[i].index == proxy)
                    _queue.RemoveAt(i);
        }

        void Run(in QueuedCommand c)
        {
            Stats.executed++;
            try
            {
                switch (c.op)
                {
                    case AgesStreamH.AGES_STREAM_OP_LOAD:
                        _loader.Load(c.index, _cells[c.index]);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_ACTIVATE:
                        Stats.activations++;
                        _loader.Activate(c.index, _cells[c.index]);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_DEACTIVATE:
                        _proxies?.HideCell(c.index);
                        _loader.Deactivate(c.index, _cells[c.index]);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_UNLOAD:
                        _proxies?.HideCell(c.index);
                        _loader.Unload(c.index, _cells[c.index]);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_PROXY_WARMUP:
                        _proxies?.Warmup(c.index);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_PROXY_SHOW:
                        _proxies?.Show(c.index);
                        break;
                    case AgesStreamH.AGES_STREAM_OP_PROXY_HIDE:
                        _proxies?.Hide(c.index);
                        break;
                }
            }
            catch (Exception e) { Debug.LogException(e); } // one broken cell must not stop the rest
        }
    }
}
