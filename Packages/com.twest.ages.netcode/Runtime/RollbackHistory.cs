// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;

namespace Ages.Netcode
{
    /// <summary>Turns frame time into whole simulation ticks.</summary>
    public struct TickClock
    {
        public readonly double TickSeconds;
        double _rest;
        public uint Tick { get; private set; }

        public TickClock(double tickSeconds) : this()
        {
            if (!(tickSeconds > 0)) throw new ArgumentOutOfRangeException(nameof(tickSeconds));
            TickSeconds = tickSeconds;
        }

        /// <summary>Returns how many ticks to simulate now, at most <paramref name="maxTicks"/>.</summary>
        public int Advance(double deltaSeconds, int maxTicks = 8)
        {
            _rest += Math.Max(0, deltaSeconds);
            int n = 0;
            while (_rest >= TickSeconds && n < maxTicks) { _rest -= TickSeconds; n++; }
            if (n == maxTicks) _rest = 0; // a long stall slows time instead of spiralling
            Tick += (uint)n;
            return n;
        }
    }

    /// <summary>
    /// The last records by tick (inputs, predicted states). After a correction for tick T: read the
    /// record at T, forget through T, then replay what is left, oldest first. Ticks must increase.
    /// </summary>
    public sealed class RollbackHistory<T> where T : struct
    {
        readonly uint[] _ticks;
        readonly T[] _values;
        int _start;
        public int Count { get; private set; }
        public int Capacity => _ticks.Length;

        public RollbackHistory(int capacity)
        {
            if (capacity <= 0) throw new ArgumentOutOfRangeException(nameof(capacity));
            _ticks = new uint[capacity];
            _values = new T[capacity];
        }

        int Slot(int i) => (_start + i) % _ticks.Length;
        public uint TickAt(int i) => i >= 0 && i < Count ? _ticks[Slot(i)] : throw new ArgumentOutOfRangeException(nameof(i));
        public ref T this[int i]
        {
            get
            {
                if (i < 0 || i >= Count) throw new ArgumentOutOfRangeException(nameof(i));
                return ref _values[Slot(i)];
            }
        }

        /// <summary>When full the oldest record is dropped.</summary>
        public void Record(uint tick, in T value)
        {
            if (Count > 0 && tick <= _ticks[Slot(Count - 1)]) throw new ArgumentException("ticks must increase", nameof(tick));
            if (Count == Capacity) { _start = Slot(1); Count--; }
            _ticks[Slot(Count)] = tick;
            _values[Slot(Count)] = value;
            Count++;
        }

        public bool TryGet(uint tick, out T value)
        {
            for (int i = Count - 1; i >= 0; i--)
                if (_ticks[Slot(i)] == tick) { value = _values[Slot(i)]; return true; }
            value = default;
            return false;
        }

        public void ForgetThrough(uint tick)
        {
            while (Count > 0 && _ticks[_start] <= tick) { _start = Slot(1); Count--; }
        }
    }
}
