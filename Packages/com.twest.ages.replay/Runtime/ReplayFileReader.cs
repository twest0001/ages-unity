// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Concurrent;
using System.IO;
using System.Threading;

namespace Ages.Replay
{
    /// <summary>Answers a player's byte-range requests on a thread, so disk reads never stall a frame.</summary>
    sealed class ReplayFileReader : IDisposable
    {
        public struct Result
        {
            public uint id;
            public byte[] data;
            public int length;
        }

        readonly FileStream _file;
        readonly BlockingCollection<(uint id, ulong offset, int size)> _requests = new BlockingCollection<(uint, ulong, int)>();
        public readonly ConcurrentQueue<Result> Results = new ConcurrentQueue<Result>();
        readonly Thread _thread;

        public long Length => _file.Length;
        public long BytesRead { get; private set; }

        public ReplayFileReader(string path)
        {
            _file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            _thread = new Thread(Run) { IsBackground = true, Name = "AGES replay reader" };
            _thread.Start();
        }

        public void Request(uint id, ulong offset, ulong size) => _requests.Add((id, offset, checked((int)size)));

        void Run()
        {
            foreach (var (id, offset, size) in _requests.GetConsumingEnumerable())
            {
                var data = new byte[size];
                int length = 0;
                try
                {
                    if (offset < (ulong)_file.Length)
                    {
                        _file.Position = (long)offset;
                        int n;
                        while (length < size && (n = _file.Read(data, length, size - length)) > 0) length += n;
                    }
                }
                catch (IOException e)
                {
                    UnityEngine.Debug.LogWarning($"[ages:replay] reading {_file.Name}: {e.Message}");
                }
                BytesRead += length;
                Results.Enqueue(new Result { id = id, data = data, length = length });
            }
        }

        public void Dispose()
        {
            _requests.CompleteAdding();
            _thread.Join();
            _file.Dispose();
            _requests.Dispose();
        }
    }
}
