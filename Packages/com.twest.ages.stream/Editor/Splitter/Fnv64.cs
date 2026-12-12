// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Text;

namespace Ages.Stream.Editor
{
    /// <summary>64-bit FNV-1a, for the "did this cell change" signatures.</summary>
    internal struct Fnv64
    {
        public ulong value;

        public static Fnv64 New() => new Fnv64 { value = 14695981039346656037UL };

        public void Add(byte b) => value = unchecked((value ^ b) * 1099511628211UL);

        public void Add(ulong v)
        {
            for (int i = 0; i < 64; i += 8) Add((byte)(v >> i));
        }

        public void Add(long v) => Add(unchecked((ulong)v));
        public void Add(int v) => Add(unchecked((ulong)v));
        public void Add(float v) => Add(unchecked((ulong)BitConverter.SingleToInt32Bits(v)));
        public void Add(double v) => Add(BitConverter.DoubleToInt64Bits(v));

        public void Add(string s)
        {
            if (s == null) { Add((byte)0); return; }
            foreach (char c in s) { Add((byte)c); Add((byte)(c >> 8)); }
            Add((byte)0xFF);
        }

        public static ulong OfFile(string path)
        {
            var h = New();
            if (!File.Exists(path)) return 0;
            foreach (byte b in File.ReadAllBytes(path)) h.Add(b);
            return h.value;
        }

        public override string ToString() => value.ToString("x16");
    }
}
