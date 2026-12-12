// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>
    /// What the ability library has registered. The library's assets are context-wide
    /// (one per process), so there is one store: worlds, tools and tests all add to it.
    /// Blobs are kept so that a hot swap can register them again, and so that a failed
    /// link can put the last good ones back.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // mirrors the library, which outlives Play sessions
    public static unsafe class AssetStore
    {
        sealed class Entry
        {
            public byte[] Blob;
            public AbilityAsset Asset;   // null for the dictionary and cue routes
        }

        static readonly Dictionary<ulong, Entry> s_Entries = new Dictionary<ulong, Entry>();
        static readonly Dictionary<string, (string name, bool common)> s_Tags =
            new Dictionary<string, (string, bool)>(StringComparer.OrdinalIgnoreCase);
        static readonly List<CueHandler> s_Handlers = new List<CueHandler>();
        static readonly List<uint> s_HandlerTags = new List<uint>();
        static readonly Dictionary<uint, string> s_TagNames = new Dictionary<uint, string>();
        static string s_CueRoot = "Cue";

        public static readonly ulong TagsAssetId = AssetIds.FromName("ages.tags");
        public static readonly ulong CueAssetId = AssetIds.FromName("ages.cues");

        public static IReadOnlyList<CueHandler> Handlers => s_Handlers;
        public static bool IsLinked { get; private set; }

        public static AbilityAsset Asset(ulong id) => s_Entries.TryGetValue(id, out var e) ? e.Asset : null;
        public static string TagName(uint id) => s_TagNames.TryGetValue(id, out var n) ? n : "#" + id.ToString("x8");
        public static IEnumerable<ulong> Ids => s_Entries.Keys;

        public static byte[] StoredBlob(ulong id) => s_Entries.TryGetValue(id, out var e) ? e.Blob : null;

        /// <summary>The assets and everything they refer to.</summary>
        public static List<AbilityAsset> Closure(IEnumerable<AbilityAsset> roots)
        {
            var seen = new HashSet<AbilityAsset>();
            var order = new List<AbilityAsset>();
            var stack = new Stack<AbilityAsset>(roots.Where(a => a != null).Reverse());
            var deps = new List<AbilityAsset>();
            while (stack.Count > 0)
            {
                var a = stack.Pop();
                if (!seen.Add(a)) continue;
                order.Add(a);
                deps.Clear();
                a.Dependencies(deps);
                for (int i = deps.Count - 1; i >= 0; i--)
                    if (deps[i] != null) stack.Push(deps[i]);
            }
            return order;
        }

        /// <summary>
        /// Cooks and registers the assets with their dependencies, the tags and the cue
        /// handlers, then links. Throws with the library's reasons; what was registered
        /// before stays usable.
        /// </summary>
        public static void Add(IEnumerable<AbilityAsset> roots, TagRegistry tags = null, CueLibrary cues = null)
        {
            Abilities.Open();
            Hook();
            var changes = new Dictionary<ulong, Entry>();
            foreach (var asset in Closure(roots ?? Enumerable.Empty<AbilityAsset>()))
            {
                ulong id = asset.Id;
                if (s_Entries.TryGetValue(id, out var old) && old.Asset != null && old.Asset != asset &&
                    old.Asset.GetType() != asset.GetType())
                    throw new InvalidOperationException($"'{asset.name}' and '{old.Asset.name}' have the same asset id");
                byte[] blob;
                try { blob = asset.Blob(); }
                catch (Exception e) { throw new InvalidOperationException($"{asset.name}: {e.Message}", e); }
                if (old == null || old.Asset != asset || !old.Blob.SequenceEqual(blob))
                    changes[id] = new Entry { Blob = blob, Asset = asset };
            }

            bool tagsChanged = Merge(tags, cues);
            if (tagsChanged || !s_Entries.ContainsKey(TagsAssetId)) BuildTagAssets(changes);
            if (changes.Count == 0 && IsLinked) return;
            Apply(changes);
        }

        static bool Merge(TagRegistry tags, CueLibrary cues)
        {
            bool changed = false;
            void AddTag(string name, bool common)
            {
                if (string.IsNullOrEmpty(name)) return;
                if (!s_Tags.TryGetValue(name, out var have) || common && !have.common)
                {
                    s_Tags[name] = (name, common);
                    // Matching sees parents, so debug names are kept for them too.
                    for (int dot = name.IndexOf('.'); dot > 0; dot = name.IndexOf('.', dot + 1))
                        s_TagNames[AgesTagId.Of(name.Substring(0, dot))] = name.Substring(0, dot);
                    s_TagNames[AgesTagId.Of(name)] = name;
                    changed = true;
                }
            }
            if (tags != null)
            {
                foreach (var t in tags.tags) AddTag(t.name, t.commonReplicated);
                if (!string.IsNullOrEmpty(tags.cueRoot)) s_CueRoot = tags.cueRoot;
            }
            AddTag(s_CueRoot, false);
            if (cues != null)
                foreach (var entry in cues.handlers)
                {
                    if (string.IsNullOrEmpty(entry.tag) || entry.handler == null) continue;
                    AddTag(entry.tag, false);
                    uint id = AgesTagId.Of(entry.tag);
                    int at = s_HandlerTags.IndexOf(id);
                    if (at < 0)
                    {
                        s_HandlerTags.Add(id);
                        s_Handlers.Add(entry.handler);
                        changed = true;
                    }
                    else if (s_Handlers[at] != entry.handler) s_Handlers[at] = entry.handler;
                }
            return changed;
        }

        static void BuildTagAssets(Dictionary<ulong, Entry> changes)
        {
            var names = s_Tags.Values.OrderBy(t => t.name, StringComparer.Ordinal).ToArray();
            var pins = new List<System.Runtime.InteropServices.GCHandle>(names.Length);
            var sources = new AgesTagSource[Math.Max(1, names.Length)];
            try
            {
                for (int i = 0; i < names.Length; i++)
                {
                    var pin = System.Runtime.InteropServices.GCHandle.Alloc(AgesCore.Utf8(names[i].name),
                        System.Runtime.InteropServices.GCHandleType.Pinned);
                    pins.Add(pin);
                    sources[i] = new AgesTagSource
                    {
                        name = (byte*)pin.AddrOfPinnedObject(),
                        flags = names[i].common ? AgesTagsH.AGES_TAG_COMMON_REPLICATED : 0u,
                    };
                }
                byte[] dictionary;
                fixed (AgesTagSource* p = sources)
                {
                    var ptr = (IntPtr)p;
                    uint count = (uint)names.Length;
                    dictionary = Abilities.Capture(w => Abilities.TagTools.Api.dict_build(Abilities.TagTools.Context,
                        (AgesTagSource*)ptr, count, AgesTagsH.AGES_TAGS_BUILD_KEEP_NAMES, (AgesWriter*)w), "dict_build");
                }
                changes[TagsAssetId] = new Entry { Blob = BlobWriter.Wrap(AgesAbilityH.AGES_AB_ASSET_TAGS, TagsAssetId, dictionary) };

                if (s_Handlers.Count == 0) return;
                fixed (byte* d = dictionary)
                    AgesCore.Check(Abilities.TagTools.Api.dict_load(Abilities.TagTools.Context, d, (ulong)dictionary.Length), "dict_load");
                var handlers = s_HandlerTags.ToArray();
                byte[] routes;
                fixed (uint* h = handlers)
                {
                    var ptr = (IntPtr)h;
                    uint count = (uint)handlers.Length;
                    uint root = AgesTagId.Of(s_CueRoot);
                    routes = Abilities.Capture(w => Abilities.TagTools.Api.cue_routes_build(Abilities.TagTools.Context,
                        root, (uint*)ptr, count, (AgesWriter*)w), "cue_routes_build");
                }
                changes[CueAssetId] = new Entry { Blob = BlobWriter.Wrap(AgesAbilityH.AGES_AB_ASSET_CUE_ROUTES, CueAssetId, routes) };
            }
            finally
            {
                foreach (var pin in pins) pin.Free();
            }
        }

        static int RegisterOne(AgesAbilityApi* api, void* ctx, byte[] blob)
        {
            fixed (byte* p = blob) return api->asset_register(ctx, p, (ulong)blob.Length);
        }

        static void Apply(Dictionary<ulong, Entry> changes)
        {
            Abilities.Handle.Complete();
            var api = Abilities.Handle.Api;
            void* ctx = Abilities.Context;
            var applied = new List<(ulong id, Entry previous)>();
            try
            {
                foreach (var kv in changes)
                {
                    s_Entries.TryGetValue(kv.Key, out var previous);
                    int r = RegisterOne(&api, ctx, kv.Value.Blob);
                    AgesHost.DrainLog();
                    AgesCore.Check(r, $"asset_register({(kv.Value.Asset != null ? kv.Value.Asset.name : "tags")})");
                    applied.Add((kv.Key, previous));
                    s_Entries[kv.Key] = kv.Value;
                }
                NativeCalcs.BindAll(&api, ctx);
                int linked = api.assets_link(ctx, AgesAbilityH.AGES_AB_LINK_REFRESH_LIVE);
                AgesHost.DrainLog();
                AgesCore.Check(linked, "assets_link (see the [ages:ability] errors above)");
                IsLinked = true;
            }
            catch
            {
                // Put the last good blobs back so running worlds keep working.
                foreach (var (id, previous) in applied)
                {
                    if (previous != null)
                    {
                        RegisterOne(&api, ctx, previous.Blob);
                        s_Entries[id] = previous;
                    }
                    else
                    {
                        api.asset_unregister(ctx, id);
                        s_Entries.Remove(id);
                    }
                }
                IsLinked = s_Entries.Count > 0 && api.assets_link(ctx, 0) >= 0;
                AgesHost.DrainLog();
                throw;
            }
        }

        /// <summary>Hot swap: the same blobs into the new image.</summary>
        internal static bool ReRegister(void* ctx, void* api)
        {
            var table = (AgesAbilityApi*)api;
            foreach (var e in s_Entries.Values)
                if (RegisterOne(table, ctx, e.Blob) < 0) return false;
            NativeCalcs.BindAll(table, ctx);
            return s_Entries.Count == 0 || table->assets_link(ctx, 0) >= 0;
        }

        /// <summary>Forgets everything. Only with no live world (tests and tools).</summary>
        public static void Clear()
        {
            if (Abilities.Handle.IsAttached)
            {
                Abilities.Handle.Complete();
                // Unregister fails while something still uses the asset; that is the point.
                foreach (var id in s_Entries.Keys.ToList())
                    if (Abilities.Api.asset_unregister(Abilities.Context, id) >= 0) s_Entries.Remove(id);
                AgesHost.DrainLog();
            }
            else s_Entries.Clear();
            s_Tags.Clear();
            s_TagNames.Clear();
            s_Handlers.Clear();
            s_HandlerTags.Clear();
            s_CueRoot = "Cue";
            IsLinked = false;
        }

        static bool s_Hooked;

        // The library was closed or reloaded: everything registered is gone.
        static void Hook()
        {
            if (s_Hooked) return;
            s_Hooked = true;
            Abilities.Handle.Closed += () =>
            {
                s_Entries.Clear();
                s_Tags.Clear();
                s_TagNames.Clear();
                s_Handlers.Clear();
                s_HandlerTags.Clear();
                IsLinked = false;
            };
        }
    }
}
