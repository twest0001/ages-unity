// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>What Burst jobs read to call ages_pcg.</summary>
    public static class PcgShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesPcgApi>> Slot = SharedStatic<ApiSlot<AgesPcgApi>>.GetOrCreate<Key>();
    }

    /// <summary>A problem the library found in a graph blob.</summary>
    public struct GraphDiagnostic
    {
        public bool error;
        public int code;      // AGES_PCG_DIAG_*
        public int nodeIndex; // -1 = the whole graph
        public int pinIndex;  // -1 = the whole node
        public string message;

        public override string ToString() =>
            $"{(error ? "error" : "warning")} {code}{(nodeIndex < 0 ? "" : $" node {nodeIndex}")}: {message}";
    }

    /// <summary>
    /// The pcg system: its handle, and the graph blobs registered with the library.
    /// Graph assets are not in the state blob, so after a hot swap they are
    /// registered again into the new image under the same ids.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class PcgSystem
    {
        public const string Name = "pcg";

        static SystemHandle<AgesPcgApi> s_Handle;
        // Registration order is kept: a subgraph is registered before its users.
        static readonly List<(ulong id, byte[] blob)> s_Assets = new List<(ulong, byte[])>();
        static readonly Dictionary<int, bool> s_Supported = new Dictionary<int, bool>();

        /// <summary>After a committed hot swap: assets are registered again; worlds re-send their sources.</summary>
        public static event Action Swapped;

        public static SystemHandle<AgesPcgApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesPcgApi>(Name, "com.twest.ages.pcg", AgesPcgH.AGES_PCG_API_MAJOR, PcgShared.Slot);
                    s_Handle.Closed += () => { s_Assets.Clear(); s_Supported.Clear(); };
                    HotSwap.Add(new Participant());
                }
                return s_Handle;
            }
        }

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

        public static SystemHandle<AgesPcgApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        // ---- graph assets ------------------------------------------------------------

        /// <summary>
        /// Validates, compiles and registers a graph blob under `id`, replacing an
        /// asset with the same id. Registering the same array again does nothing.
        /// Throws on a structurally invalid blob; node problems are diagnostics.
        /// </summary>
        public static void RegisterAsset(ulong id, byte[] blob)
        {
            if (id == 0) throw new ArgumentException("a graph asset id must not be 0", nameof(id));
            if (blob == null || blob.Length == 0) throw new ArgumentException("empty graph blob", nameof(blob));
            Open();
            int i = s_Assets.FindIndex(a => a.id == id);
            if (i >= 0 && ReferenceEquals(s_Assets[i].blob, blob)) return;
            AgesCore.Check(Register(id, blob, Handle.Context, ref Handle.Api), "asset_register");
            if (i >= 0) s_Assets[i] = (id, blob);
            else s_Assets.Add((id, blob));
        }

        public static void UnregisterAsset(ulong id)
        {
            int i = s_Assets.FindIndex(a => a.id == id);
            if (i < 0 || !Handle.IsAttached) return;
            Handle.Api.asset_unregister(Handle.Context, id);
            s_Assets.RemoveAt(i);
        }

        public static List<GraphDiagnostic> Diagnostics(ulong id)
        {
            var result = new List<GraphDiagnostic>();
            Open();
            uint count = 0;
            Handle.Api.asset_diagnostics(Handle.Context, id, null, 0, &count);
            if (count == 0) return result;
            var items = new AgesPcgDiag[count];
            fixed (AgesPcgDiag* p = items)
            {
                if (Handle.Api.asset_diagnostics(Handle.Context, id, p, count, &count) < 0) return result;
                for (int i = 0; i < count; i++)
                    result.Add(new GraphDiagnostic
                    {
                        error = p[i].severity >= AgesAbiH.AGES_LOG_ERROR,
                        code = p[i].code,
                        nodeIndex = unchecked((int)p[i].node_index),
                        pinIndex = unchecked((int)p[i].pin_index),
                        message = AgesCore.FromUtf8(p[i].message, (int)AgesPcgH.AGES_PCG_DIAG_MESSAGE_BYTES),
                    });
            }
            return result;
        }

        /// <summary>True if the loaded library implements a node kind (builds differ by milestone).</summary>
        public static bool SupportsNode(int kind)
        {
            if (s_Supported.TryGetValue(kind, out bool known)) return known;
            var g = new GraphBlobBuilder("probe");
            int node = g.AddNode(kind);
            // Feed every input so the only diagnostic left is an unknown kind.
            var info = NodeCatalog.Find(kind);
            if (info != null)
            {
                int any = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_GET_SOURCES);
                foreach (var pin in info.Pins)
                    if (!pin.Output) g.Connect(any, "Out", node, pin.Label);
            }
            const ulong ProbeId = ulong.MaxValue;
            RegisterAsset(ProbeId, g.Build());
            bool ok = !Diagnostics(ProbeId).Exists(d => d.code == AgesPcgH.AGES_PCG_DIAG_UNKNOWN_NODE_KIND);
            UnregisterAsset(ProbeId);
            return s_Supported[kind] = ok;
        }

        // ---- names ---------------------------------------------------------------------

        /// <summary>The name id of a string, with its text known to the library (for display).</summary>
        public static uint RegisterName(string text)
        {
            Open();
            uint id = AgesCore.NameId(text);
            fixed (byte* p = AgesCore.Utf8(text ?? ""))
                Handle.Api.name_register(Handle.Context, p, &id);
            return id;
        }

        /// <summary>Text of a name id, or of a STRING attribute's string id.</summary>
        public static string Text(AgesPcgWorld world, uint id, bool isString = false)
        {
            if (!Handle.IsAttached) return "";
            const int Max = 256;
            byte* buffer = stackalloc byte[Max];
            uint length = 0;
            int r = Handle.Api.strings_get(Handle.Context, world, id, isString ? 1u : 0u, buffer, Max, &length);
            return r < 0 ? "" : AgesCore.FromUtf8(buffer, Max);
        }

        static int Register(ulong id, byte[] blob, void* ctx, ref AgesPcgApi api)
        {
            var info = new AgesPcgAssetInfo { size = (uint)sizeof(AgesPcgAssetInfo), version = AgesPcgH.AGES_PCG_ASSET_INFO_VERSION };
            fixed (byte* p = blob)
                return api.asset_register(ctx, id, new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 }, &info);
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesPcgApi table = *(AgesPcgApi*)api;
                foreach (var (id, blob) in s_Assets)
                {
                    int r = Register(id, blob, ctx, ref table);
                    if (r < 0)
                    {
                        Debug.LogWarning($"[ages] pcg asset {id} did not register into the new image: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report)
            {
                s_Supported.Clear(); // the new image may implement more nodes
                Swapped?.Invoke();
            }
        }
    }
}
