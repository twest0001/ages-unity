// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Text;

namespace Ages.Ability
{
    /// <summary>Case-insensitive tag id, identical to ages_tag_id in ages_tags.h.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a pure function's cache
    public static class AgesTagId
    {
        static readonly System.Collections.Concurrent.ConcurrentDictionary<string, uint> s_Cache =
            new System.Collections.Concurrent.ConcurrentDictionary<string, uint>(StringComparer.Ordinal);

        /// <summary>Cached, so looking a name up again allocates nothing.</summary>
        public static uint Of(string name)
        {
            if (string.IsNullOrEmpty(name)) return AgesTagsH.AGES_TAG_NONE;
            if (!s_Cache.TryGetValue(name, out var id)) s_Cache[name] = id = AgesCore.TagId(name);
            return id;
        }
    }

    /// <summary>Attribute and curve-row ids (ages_name_id), cached like tag ids.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesName
    {
        static readonly System.Collections.Concurrent.ConcurrentDictionary<string, uint> s_Cache =
            new System.Collections.Concurrent.ConcurrentDictionary<string, uint>(StringComparer.Ordinal);

        public static uint Id(string name)
        {
            if (!s_Cache.TryGetValue(name ?? "", out var id)) s_Cache[name ?? ""] = id = AgesCore.NameId(name);
            return id;
        }
    }

    /// <summary>Asset ids: xxHash64 of the asset GUID (32 hex characters). Never zero.</summary>
    public static class AssetIds
    {
        const ulong P1 = 11400714785074694791UL, P2 = 14029467366897019727UL, P3 = 1609587929392839161UL,
            P4 = 9650029242287828579UL, P5 = 2870177450012600261UL;

        static ulong Rotl(ulong x, int r) => (x << r) | (x >> (64 - r));
        static ulong Round(ulong acc, ulong input) => Rotl(acc + input * P2, 31) * P1;
        static ulong Merge(ulong h, ulong v) => (h ^ Round(0, v)) * P1 + P4;

        public static ulong XxHash64(byte[] data, ulong seed = 0)
        {
            unchecked
            {
                int i = 0, n = data.Length;
                ulong h;
                if (n >= 32)
                {
                    ulong v1 = seed + P1 + P2, v2 = seed + P2, v3 = seed, v4 = seed - P1;
                    for (; i + 32 <= n; i += 32)
                    {
                        v1 = Round(v1, BitConverter.ToUInt64(data, i));
                        v2 = Round(v2, BitConverter.ToUInt64(data, i + 8));
                        v3 = Round(v3, BitConverter.ToUInt64(data, i + 16));
                        v4 = Round(v4, BitConverter.ToUInt64(data, i + 24));
                    }
                    h = Rotl(v1, 1) + Rotl(v2, 7) + Rotl(v3, 12) + Rotl(v4, 18);
                    h = Merge(h, v1); h = Merge(h, v2); h = Merge(h, v3); h = Merge(h, v4);
                }
                else h = seed + P5;
                h += (ulong)n;
                for (; i + 8 <= n; i += 8) h = Rotl(h ^ Round(0, BitConverter.ToUInt64(data, i)), 27) * P1 + P4;
                if (i + 4 <= n) { h = Rotl(h ^ (BitConverter.ToUInt32(data, i) * P1), 23) * P2 + P3; i += 4; }
                for (; i < n; i++) h = Rotl(h ^ (data[i] * P5), 11) * P1;
                h ^= h >> 33; h *= P2; h ^= h >> 29; h *= P3; h ^= h >> 32;
                return h;
            }
        }

        public static ulong FromGuid(string guid)
        {
            ulong id = XxHash64(Encoding.ASCII.GetBytes((guid ?? "").ToLowerInvariant()));
            return id == 0 ? 1 : id;
        }

        /// <summary>For assets built in code. Stable for a given name, so saves and tests repeat.</summary>
        public static ulong FromName(string name) => FromGuid("code:" + name);
    }
}
