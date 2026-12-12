// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;

namespace Ages.Clips
{
    /// <summary>One stored frame: a JPEG of the whole picture and, when vertical recording is on, a JPEG of the 9:16 crop.</summary>
    public sealed class ClipFrame
    {
        public double time;
        public int width, height;
        public byte[] full;
        public int vertWidth;
        public byte[] vertical;
        public int Bytes => (full?.Length ?? 0) + (vertical?.Length ?? 0) + 64;
    }

    /// <summary>
    /// The ring buffer of encoded frames. Frames are added from worker threads and read from any thread; a frame is never changed after it is added,
    /// so a snapshot is just a copy of the list of references.
    /// </summary>
    public sealed class ClipRing
    {
        readonly object _lock = new object();
        readonly LinkedList<ClipFrame> _frames = new LinkedList<ClipFrame>();
        long _bytes;

        public float MaxSeconds { get; set; } = 30f;
        public long MaxBytes { get; set; } = 256L * 1024 * 1024;

        public int Count { get { lock (_lock) return _frames.Count; } }
        public long Bytes { get { lock (_lock) return _bytes; } }

        public float Seconds
        {
            get
            {
                lock (_lock) return _frames.Count < 2 ? 0f : (float)(_frames.Last.Value.time - _frames.First.Value.time);
            }
        }

        public void Add(ClipFrame f)
        {
            lock (_lock)
            {
                // Frames are encoded on several threads and can finish out of order; keep the list sorted by time.
                var n = _frames.Last;
                while (n != null && n.Value.time > f.time) n = n.Previous;
                if (n == null) _frames.AddFirst(f); else _frames.AddAfter(n, f);
                _bytes += f.Bytes;
                Trim();
            }
        }

        void Trim()
        {
            double newest = _frames.Last.Value.time;
            while (_frames.Count > 1 && (newest - _frames.First.Value.time > MaxSeconds || _bytes > MaxBytes))
            {
                _bytes -= _frames.First.Value.Bytes;
                _frames.RemoveFirst();
            }
        }

        public void Clear()
        {
            lock (_lock) { _frames.Clear(); _bytes = 0; }
        }

        /// <summary>The newest frames covering up to <paramref name="seconds"/>, all with the same picture size as the newest frame.</summary>
        public ClipFrame[] Snapshot(float seconds, bool vertical = false)
        {
            lock (_lock)
            {
                if (_frames.Count == 0) return new ClipFrame[0];
                var newest = _frames.Last.Value;
                var list = new List<ClipFrame>();
                for (var n = _frames.Last; n != null; n = n.Previous)
                {
                    var f = n.Value;
                    if (newest.time - f.time > seconds) break;
                    if (f.width != newest.width || f.height != newest.height) break;
                    if (vertical && (f.vertical == null || f.vertWidth != newest.vertWidth)) break;
                    list.Add(f);
                }
                list.Reverse();
                return list.ToArray();
            }
        }
    }
}
