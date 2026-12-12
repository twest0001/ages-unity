// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Buffers;
using System.Collections.Concurrent;
using System.IO;
using System.Threading;

namespace Ages.Replay
{
    /// <summary>
    /// Applies a recorder's write ops to a file on its own thread, in order. Ops are
    /// copied into pooled buffers on the main thread (their data dies at the next call
    /// into the library). The file is shared for reading, so a player can follow it live.
    /// </summary>
    public sealed class ReplayFileWriter : IReplayOpSink, IDisposable
    {
        struct Op
        {
            public ulong offset;
            public byte[] data;
            public int length;
        }

        readonly FileStream _file;
        readonly BlockingCollection<Op> _queue = new BlockingCollection<Op>();
        readonly Thread _thread;
        int _queued;
        volatile Exception _error;
        bool _disposed;

        public string Path { get; }
        /// <summary>Ops copied but not yet written.</summary>
        public int QueuedOps => Volatile.Read(ref _queued);
        /// <summary>The first I/O failure, or null. After one, later ops are discarded.</summary>
        public Exception Error => _error;

        public ReplayFileWriter(string path)
        {
            Path = System.IO.Path.GetFullPath(path);
            Directory.CreateDirectory(System.IO.Path.GetDirectoryName(Path));
            _file = new FileStream(Path, FileMode.Create, FileAccess.Write, FileShare.Read, 64 * 1024);
            _thread = new Thread(Run) { IsBackground = true, Name = "AGES replay writer" };
            _thread.Start();
        }

        public void Apply(ulong offset, ReadOnlySpan<byte> data, uint kind)
        {
            if (_disposed) throw new ObjectDisposedException(nameof(ReplayFileWriter));
            var copy = ArrayPool<byte>.Shared.Rent(Math.Max(1, data.Length));
            data.CopyTo(copy);
            Interlocked.Increment(ref _queued);
            _queue.Add(new Op { offset = offset, data = copy, length = data.Length });
        }

        void Run()
        {
            foreach (var op in _queue.GetConsumingEnumerable())
            {
                try
                {
                    if (_error == null)
                    {
                        _file.Position = (long)op.offset;
                        _file.Write(op.data, 0, op.length);
                        // Readers of the live file see whole ops, not a half-filled buffer.
                        if (_queue.Count == 0) _file.Flush();
                    }
                }
                catch (Exception e) { _error = e; }
                finally
                {
                    ArrayPool<byte>.Shared.Return(op.data);
                    Interlocked.Decrement(ref _queued);
                }
            }
        }

        /// <summary>Writes what is queued, flushes and closes. Throws the first I/O failure.</summary>
        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            _queue.CompleteAdding();
            _thread.Join();
            _file.Dispose();
            _queue.Dispose();
            if (_error != null) throw new IOException($"writing {Path} failed: {_error.Message}", _error);
        }
    }
}
