// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reads the few fields of a cooked blob that the engine side needs (layout: ages_hair_asset.h).
using System;

namespace Ages.Hair
{
    static class HairBlob
    {
        const int AssetHeader = 32, BindingHeader = 48, SectionSize = 24;

        /// <summary>The mesh vertex indices that hair roots hang on, in binding order.</summary>
        public static int[] UniqueVertices(byte[] blob)
        {
            uint tag = 'U' | ((uint)'V' << 8) | ((uint)'T' << 16) | ((uint)'X' << 24);
            int sections = (int)BitConverter.ToUInt32(blob, AssetHeader);
            for (int i = 0; i < sections; i++)
            {
                int at = AssetHeader + BindingHeader + i * SectionSize;
                if (BitConverter.ToUInt32(blob, at) != tag) continue;
                int offset = checked((int)BitConverter.ToUInt64(blob, at + 8));
                int count = checked((int)BitConverter.ToUInt64(blob, at + 16));
                var result = new int[count];
                Buffer.BlockCopy(blob, offset, result, 0, count * 4);
                return result;
            }
            throw new InvalidOperationException("The binding blob has no vertex section.");
        }
    }
}
