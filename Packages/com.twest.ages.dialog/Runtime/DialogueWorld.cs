// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Dialog
{
    /// <summary>What Burst jobs read to call ages_dialog.</summary>
    public static class DialogueShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesDialogApi>> Slot =
            SharedStatic<ApiSlot<AgesDialogApi>>.GetOrCreate<Key>();
    }

    /// <summary>A command the library wrote, kept for the debugger.</summary>
    public struct DialogueLogEntry
    {
        public int frame;
        public AgesDialogCmd command;
    }

    /// <summary>
    /// The dialog system: its handle, the registered assets and the calls into the
    /// library. Assets are not in the state blob, so they are registered again into
    /// every new image under the same ids. Main thread only.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class DialogueWorld
    {
        public const string Name = "dialog";
        const int LogCapacity = 512;

        static SystemHandle<AgesDialogApi> s_Handle;
        // The blob of each asset known to be in the loaded library.
        static readonly Dictionary<ulong, byte[]> s_Live = new Dictionary<ulong, byte[]>();
        static readonly Dictionary<ulong, DialogueAsset> s_Assets = new Dictionary<ulong, DialogueAsset>();
        static readonly Dictionary<uint, string> s_Text = new Dictionary<uint, string>();
        static readonly Dictionary<uint, string> s_Names = new Dictionary<uint, string>();
        // One call's commands; copied out before anything else may call the library.
        static readonly AgesDialogCmd[] s_Commands = new AgesDialogCmd[AgesDialogH.AGES_DIALOG_MAX_CMDS];
        static readonly List<DialogueLogEntry> s_Log = new List<DialogueLogEntry>();

        /// <summary>Replaces the text of a line or choice (key, authored text): localisation goes here.</summary>
        public static Func<uint, string, string> TextResolver;

        /// <summary>The last commands, oldest first. Filled in the editor only.</summary>
        public static IReadOnlyList<DialogueLogEntry> Log => s_Log;

        public static SystemHandle<AgesDialogApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesDialogApi>(Name, "com.twest.ages.dialog",
                                                               AgesDialogH.AGES_DIALOG_API_MAJOR, DialogueShared.Slot);
                    s_Handle.Closed += OnClosed;
                    HotSwap.Add(new Assets());
                }
                return s_Handle;
            }
        }

        public static bool IsAttached => s_Handle != null && s_Handle.IsAttached;

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before
        // anything (a queued swap included) touches it. Never opens or initialises.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        public static SystemHandle<AgesDialogApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        static void OnClosed()
        {
            s_Live.Clear();
            s_Log.Clear();
        }

        // ---- assets ------------------------------------------------------------

        [Serializable]
        class Stored
        {
            [Tooltip("Identifier of the dialogue asset this saved data belongs to.")]
            public ulong id;
            [Tooltip("Saved dialogue data stored as base64 text.")]
            public string blob; // base64
        }

        [Serializable]
        class Store { public List<Stored> assets = new List<Stored>(); }

        static Store s_Store;
        const string StoreKey = "Ages.Dialog.Assets";

        static Store Registry
        {
            get
            {
                if (s_Store != null) return s_Store;
#if UNITY_EDITOR
                string json = UnityEditor.SessionState.GetString(StoreKey, "");
                if (json.Length > 0) s_Store = JsonUtility.FromJson<Store>(json);
#endif
                return s_Store ?? (s_Store = new Store());
            }
        }

        static void SaveRegistry()
        {
#if UNITY_EDITOR
            UnityEditor.SessionState.SetString(StoreKey, JsonUtility.ToJson(Registry));
#endif
        }

        /// <summary>
        /// Registers the asset and the ones it links into. Cheap when nothing changed;
        /// after an edit it replaces the old blob and running conversations keep their place.
        /// </summary>
        public static void Register(DialogueAsset asset)
        {
            if (asset == null) throw new ArgumentNullException(nameof(asset));
            Open();
            Register(asset, new HashSet<DialogueAsset>());
        }

        static void Register(DialogueAsset asset, HashSet<DialogueAsset> visited)
        {
            if (!visited.Add(asset)) return;
            foreach (var other in asset.linkedAssets)
                if (other != null) Register(other, visited);

            ulong id = asset.Id;
            byte[] blob = asset.Blob; // Cook() makes a new array
            s_Assets[id] = asset;
            if (s_Live.TryGetValue(id, out var live) && ReferenceEquals(live, blob)) return;
            asset.CollectText(s_Text, s_Names);
            Handle.Complete();
            AgesCore.Check(Register(id, blob, Handle.Context, ref Handle.Api), "asset_register");
            s_Live[id] = blob;
            var stored = new Stored { id = id, blob = Convert.ToBase64String(blob) };
            int i = Registry.assets.FindIndex(a => a.id == id);
            if (i < 0) Registry.assets.Add(stored);
            else Registry.assets[i] = stored;
            SaveRegistry();
        }

        static int Register(ulong id, byte[] blob, void* ctx, ref AgesDialogApi api)
        {
            fixed (byte* p = blob)
                return api.asset_register(ctx, id, new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 });
        }

        public static void ForgetAssets()
        {
            Registry.assets.Clear();
            s_Live.Clear();
            s_Assets.Clear();
            SaveRegistry();
        }

        /// <summary>The authoring asset behind a registered id; null after a script reload until re-registered.</summary>
        public static DialogueAsset FindAsset(ulong id) => s_Assets.TryGetValue(id, out var a) && a != null ? a : null;

        public static string Text(uint textId)
        {
            if (textId == 0) return "";
            s_Text.TryGetValue(textId, out string authored);
            return TextResolver != null ? TextResolver(textId, authored) : authored ?? $"#{textId:x8}";
        }

        public static string NameOf(uint nameId) =>
            nameId == 0 ? "" : s_Names.TryGetValue(nameId, out var n) ? n : $"#{nameId:x8}";

        /// <summary>Makes a string known under its key, for text a task supplies at run time.</summary>
        public static uint AddText(string text)
        {
            if (string.IsNullOrEmpty(text)) return 0;
            uint key = AgesCore.NameId(text);
            s_Text[key] = text;
            return key;
        }

        public static uint AddName(string name)
        {
            if (string.IsNullOrEmpty(name)) return 0;
            uint key = AgesCore.NameId(name);
            s_Names[key] = name;
            return key;
        }

        // ---- instances ---------------------------------------------------------

        public static AgesDialogInstance Create(DialogueAsset asset, ulong user, ulong seed)
        {
            Register(asset);
            Handle.Complete();
            AgesDialogInstance instance;
            AgesCore.Check(Handle.Api.instance_create(Handle.Context, asset.Id, user, seed, &instance), "instance_create");
            return instance;
        }

        public static void Destroy(AgesDialogInstance instance)
        {
            if (!IsAttached || instance.id == 0) return;
            Handle.Complete();
            Handle.Api.instance_destroy(Handle.Context, instance); // stale after Close is harmless
        }

        public static bool TryGetInfo(AgesDialogInstance instance, out AgesDialogInstanceInfo info)
        {
            var i = new AgesDialogInstanceInfo
            {
                size = (uint)sizeof(AgesDialogInstanceInfo),
                version = AgesDialogH.AGES_DIALOG_INSTANCE_INFO_VERSION,
            };
            bool ok = IsAttached && instance.id != 0 && Handle.Api.instance_info(Handle.Context, instance, &i) >= 0;
            info = i;
            return ok;
        }

        public static void WriteVariable(AgesDialogInstance instance, int index, uint bits)
        {
            Handle.Complete();
            var write = new AgesDialogVarWrite { inst = instance, index = (uint)index, bits = bits };
            AgesCore.Check(Handle.Api.vars_write(Handle.Context, &write, 1), "vars_write");
        }

        public static bool TryReadVariable(AgesDialogInstance instance, int index, out uint bits)
        {
            uint value = 0;
            bool ok = IsAttached && index >= 0
                && Handle.Api.vars_read(Handle.Context, instance, (uint)index, 1, &value) >= 0;
            bits = value;
            return ok;
        }

        /// <summary>Fills <paramref name="into"/> with the offered choices; returns how many.</summary>
        public static int ReadChoices(AgesDialogInstance instance, List<AgesDialogChoice> into)
        {
            into.Clear();
            if (!IsAttached) return 0;
            const int Capacity = (int)AgesDialogH.AGES_DIALOG_MAX_CHOICES + 1; // plus "continue"
            var buffer = stackalloc AgesDialogChoice[Capacity];
            uint count = 0;
            if (Handle.Api.choices_read(Handle.Context, instance, buffer, Capacity, &count) < 0) return 0;
            for (int i = 0; i < Math.Min((int)count, Capacity); i++) into.Add(buffer[i]);
            return into.Count;
        }

        public static void ListInstances(List<AgesDialogInstance> into)
        {
            into.Clear();
            if (!IsAttached) return;
            const int Page = 64;
            var page = stackalloc AgesDialogInstance[Page];
            uint total = 0;
            for (uint first = 0; ; first += Page)
            {
                if (Handle.Api.instance_list(Handle.Context, first, Page, page, &total) < 0) return;
                for (int i = 0; i < Page && first + i < total; i++) into.Add(page[i]);
                if (first + Page >= total) return;
            }
        }

        // ---- calls that write commands -----------------------------------------

        enum Op { Start, Choose, Complete, Refresh, Abort }

        public static int Start(AgesDialogInstance instance, uint entry, uint identifier, Queue<AgesDialogCmd> into) =>
            Call(Op.Start, instance, entry, identifier, default, into);

        public static int Choose(AgesDialogInstance instance, uint serial, int choice, Queue<AgesDialogCmd> into) =>
            Call(Op.Choose, instance, serial, (uint)choice, default, into);

        public static int Complete(AgesDialogInstance instance, uint serial, AgesDialogResult result,
                                   Queue<AgesDialogCmd> into) =>
            Call(Op.Complete, instance, serial, 0, result, into);

        public static int RefreshChoices(AgesDialogInstance instance, Queue<AgesDialogCmd> into) =>
            Call(Op.Refresh, instance, 0, 0, default, into);

        public static int Abort(AgesDialogInstance instance, Queue<AgesDialogCmd> into) =>
            Call(Op.Abort, instance, 0, 0, default, into);

        static int Call(Op op, AgesDialogInstance instance, uint a, uint b, AgesDialogResult result,
                        Queue<AgesDialogCmd> into)
        {
            Handle.Complete();
            uint count = 0;
            int r;
            fixed (AgesDialogCmd* p = s_Commands)
            {
                var view = new AgesView { data = p, count = (ulong)s_Commands.Length, stride = (uint)sizeof(AgesDialogCmd) };
                ref var api = ref Handle.Api;
                void* ctx = Handle.Context;
                switch (op)
                {
                    case Op.Start: r = api.start(ctx, instance, a, b, &view, &count); break;
                    case Op.Choose: r = api.choose(ctx, instance, a, b, &view, &count); break;
                    case Op.Complete: r = api.complete(ctx, instance, a, &result, &view, &count); break;
                    case Op.Refresh: r = api.refresh(ctx, instance, &view, &count); break;
                    default: r = api.abort(ctx, instance, &view, &count); break;
                }
            }
            if (r < 0) return r;
            for (int i = 0; i < (int)count; i++)
            {
                into.Enqueue(s_Commands[i]);
#if UNITY_EDITOR
                if (s_Log.Count >= LogCapacity) s_Log.RemoveRange(0, LogCapacity / 4);
                s_Log.Add(new DialogueLogEntry { frame = Time.frameCount, command = s_Commands[i] });
#endif
            }
            return r;
        }

        sealed class Assets : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesDialogApi table = *(AgesDialogApi*)api;
                foreach (var a in Registry.assets)
                {
                    int r = Register(a.id, Convert.FromBase64String(a.blob), ctx, ref table);
                    if (r < 0)
                    {
                        Debug.LogWarning($"[ages] dialogue asset {a.id} did not register into the new image: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
