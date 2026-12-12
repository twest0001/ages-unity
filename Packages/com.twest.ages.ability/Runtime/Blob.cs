// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections.LowLevel.Unsafe;

namespace Ages.Ability
{
    /// <summary>
    /// Builds one asset blob: the fixed struct (which starts with ages_ab_asset_header),
    /// then spans appended at 8-byte alignment. Offsets are bytes from the start.
    /// </summary>
    public sealed unsafe class BlobWriter
    {
        byte[] _data = new byte[512];
        int _size;

        public BlobWriter(int headerStructSize) => _size = headerStructSize;

        void Grow(int need)
        {
            if (need <= _data.Length) return;
            int n = _data.Length;
            while (n < need) n *= 2;
            Array.Resize(ref _data, n);
        }

        public AgesAbSpan Add<T>(IReadOnlyList<T> items) where T : unmanaged
        {
            if (items == null || items.Count == 0) return default;
            int stride = sizeof(T);
            int at = (_size + 7) & ~7;
            Grow(at + items.Count * stride);
            fixed (byte* p = _data)
                for (int i = 0; i < items.Count; i++)
                {
                    T v = items[i];
                    UnsafeUtility.MemCpy(p + at + i * stride, &v, stride);
                }
            _size = at + items.Count * stride;
            return new AgesAbSpan { offset = (uint)at, count = (uint)items.Count };
        }

        /// <summary>A nested blob (a tag query): count is in bytes.</summary>
        public AgesAbSpan AddBytes(byte[] bytes) => bytes == null || bytes.Length == 0 ? default : Add<byte>(bytes);

        public byte[] Finish<T>(ref T head, int kind, uint version, ulong id) where T : unmanaged
        {
            int total = (_size + 7) & ~7;
            Grow(total);
            Grow(sizeof(T));
            fixed (byte* p = _data)
            fixed (T* h = &head)
            {
                UnsafeUtility.MemCpy(p, h, sizeof(T));
                *(AgesAbAssetHeader*)p = new AgesAbAssetHeader
                {
                    magic = AgesAbilityH.AGES_AB_ASSET_MAGIC,
                    kind = kind,
                    version = version,
                    id = id,
                    total_size = (ulong)total,
                };
            }
            var result = new byte[total];
            Array.Copy(_data, result, total);
            return result;
        }

        /// <summary>header + an inner blob (the TAGS and CUE_ROUTES assets).</summary>
        public static byte[] Wrap(int kind, ulong id, byte[] inner)
        {
            var blob = new byte[sizeof(AgesAbAssetHeader) + inner.Length];
            Array.Copy(inner, 0, blob, sizeof(AgesAbAssetHeader), inner.Length);
            fixed (byte* p = blob)
                *(AgesAbAssetHeader*)p = new AgesAbAssetHeader
                {
                    magic = AgesAbilityH.AGES_AB_ASSET_MAGIC,
                    kind = kind,
                    version = 1,
                    id = id,
                    total_size = (ulong)blob.Length,
                };
            return blob;
        }
    }
}
