// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>Managed form of ages_stream_gen_input.</summary>
    public sealed class StreamGenerateInput
    {
        public AgesStreamGridDesc[] grids;
        public AgesStreamLayerDesc[] layers;
        public uint[] layerIndices;
        public AgesStreamGenObject[] objects;
        public AgesStreamGenRef[] references;
        public AgesStreamGenProxyLayer[] proxyLayers;
        /// <summary>AGES_STREAM_LAYOUT_*</summary>
        public uint flags;
        public BoundsMode boundsMode;
    }

    /// <summary>Managed form of ages_stream_gen_output. Payloads are 0: the caller fills them.</summary>
    public sealed class StreamGenerateOutput
    {
        public AgesStreamCellDesc[] cells;
        public uint[] layerIndices;
        /// <summary>Per input object: its cell.</summary>
        public uint[] objectCells;
        /// <summary>Per input object: its reference cluster.</summary>
        public uint[] objectClusters;
        public AgesStreamProxyDesc[] proxies;
        public int clusterCount;
        /// <summary>Warnings the library logged while generating (cluster conflicts and the like).</summary>
        public readonly List<string> warnings = new List<string>();
    }

    /// <summary>The offline half of the library, for editor tools: generate and cook.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // statics are reset or kept on purpose
    public static unsafe class StreamingNative
    {
        /// <summary>Loads the library if needed. False (with a console warning) when it can't be loaded.</summary>
        public static bool TryGetApi(out SystemHandle<AgesStreamApi> system)
        {
            system = null;
            try
            {
                system = StreamSystem.Open();
                return true;
            }
            catch (Exception e)
            {
                Debug.LogWarning($"[ages stream] the native library is not available: {e.Message}");
                return false;
            }
        }

        static SystemHandle<AgesStreamApi> Require()
        {
            var system = StreamSystem.Open();
            system.Complete();
            return system;
        }

        public static AgesStreamConfig DefaultConfig()
        {
            var system = Require();
            var config = new AgesStreamConfig { size = (uint)sizeof(AgesStreamConfig), version = 1 };
            AgesCore.Check(system.Api.config_default(system.Context, &config), "config_default");
            return config;
        }

        /// <summary>Splits objects into cells and proxies. Deterministic for equal input.</summary>
        public static StreamGenerateOutput Generate(StreamGenerateInput input)
        {
            var system = Require();
            var output = new StreamGenerateOutput();
            void Log(string message, string stack, LogType type)
            {
                if (type == LogType.Warning && message.StartsWith("[ages:stream]")) output.warnings.Add(message);
            }

            var pins = new List<GCHandle>();
            AgesCview In<T>(T[] array) where T : unmanaged
            {
                if (array == null || array.Length == 0) return new AgesCview { stride = (uint)sizeof(T) };
                var pin = GCHandle.Alloc(array, GCHandleType.Pinned);
                pins.Add(pin);
                return new AgesCview { data = (void*)pin.AddrOfPinnedObject(), count = (ulong)array.Length, stride = (uint)sizeof(T) };
            }
            AgesView Out<T>(T[] array) where T : unmanaged
            {
                var v = In(array);
                return new AgesView { data = v.data, count = v.count, stride = v.stride };
            }

            Application.logMessageReceived += Log;
            try
            {
                var desc = new AgesStreamGenInput
                {
                    size = (uint)sizeof(AgesStreamGenInput),
                    version = 1,
                    grids = In(input.grids),
                    layers = In(input.layers),
                    layer_indices = In(input.layerIndices),
                    objects = In(input.objects),
                    references = In(input.references),
                    proxy_layers = In(input.proxyLayers),
                    flags = input.flags,
                    bounds_mode = (uint)input.boundsMode,
                };
                var sizes = new AgesStreamGenOutput { size = (uint)sizeof(AgesStreamGenOutput), version = 1 };
                sizes.cells.stride = (uint)sizeof(AgesStreamCellDesc);
                sizes.layer_indices.stride = sizeof(uint);
                sizes.object_cells.stride = sizeof(uint);
                sizes.object_clusters.stride = sizeof(uint);
                sizes.proxies.stride = (uint)sizeof(AgesStreamProxyDesc);
                int r = system.Api.generate(system.Context, &desc, &sizes);
                AgesHost.DrainLog();
                if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "generate");
                output.warnings.Clear(); // the sizing call repeats them

                int objects = input.objects?.Length ?? 0;
                output.cells = new AgesStreamCellDesc[checked((int)sizes.cell_count)];
                output.layerIndices = new uint[checked((int)sizes.layer_index_count)];
                output.proxies = new AgesStreamProxyDesc[checked((int)sizes.proxy_count)];
                output.objectCells = new uint[objects];
                output.objectClusters = new uint[objects];
                var result = sizes;
                result.cells = Out(output.cells);
                result.layer_indices = Out(output.layerIndices);
                result.object_cells = Out(output.objectCells);
                result.object_clusters = Out(output.objectClusters);
                result.proxies = Out(output.proxies);
                r = system.Api.generate(system.Context, &desc, &result);
                AgesHost.DrainLog();
                AgesCore.Check(r, "generate");
                output.clusterCount = checked((int)result.cluster_count);
                return output;
            }
            finally
            {
                Application.logMessageReceived -= Log;
                foreach (var pin in pins) pin.Free();
            }
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }

        /// <summary>
        /// Validates a layout and returns the cooked blob. Cells and proxies keep
        /// their order, which must be the order of StreamingLayout.cells / .proxies.
        /// </summary>
        public static byte[] CookLayout(AgesStreamGridDesc[] grids, AgesStreamLayerDesc[] layers, uint[] layerIndices,
                                        AgesStreamCellDesc[] cells, AgesStreamProxyDesc[] proxies, uint flags = 0)
        {
            var system = Require();
            var stream = new MemoryStream();
            var self = GCHandle.Alloc(stream);
            try
            {
                fixed (AgesStreamGridDesc* g = grids)
                fixed (AgesStreamLayerDesc* l = layers)
                fixed (uint* li = layerIndices)
                fixed (AgesStreamCellDesc* c = cells)
                fixed (AgesStreamProxyDesc* p = proxies)
                {
                    var desc = new AgesStreamLayoutDesc
                    {
                        size = (uint)sizeof(AgesStreamLayoutDesc),
                        version = 1,
                        grids = new AgesCview { data = g, count = (ulong)(grids?.Length ?? 0), stride = (uint)sizeof(AgesStreamGridDesc) },
                        layers = new AgesCview { data = l, count = (ulong)(layers?.Length ?? 0), stride = (uint)sizeof(AgesStreamLayerDesc) },
                        layer_indices = new AgesCview { data = li, count = (ulong)(layerIndices?.Length ?? 0), stride = sizeof(uint) },
                        cells = new AgesCview { data = c, count = (ulong)(cells?.Length ?? 0), stride = (uint)sizeof(AgesStreamCellDesc) },
                        proxies = new AgesCview { data = p, count = (ulong)(proxies?.Length ?? 0), stride = (uint)sizeof(AgesStreamProxyDesc) },
                        flags = flags,
                    };
                    var writer = new AgesWriter
                    {
                        user = (void*)GCHandle.ToIntPtr(self),
                        write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                    };
                    int r = system.Api.layout_cook(system.Context, &desc, &writer);
                    AgesHost.DrainLog();
                    AgesCore.Check(r, "layout_cook");
                }
                return stream.ToArray();
            }
            finally { self.Free(); }
        }

        /// <summary>
        /// A stable id for cooked bytes: what StreamingLayout.layoutHash should hold,
        /// and the asset id the world registers the layout under (64-bit FNV-1a).
        /// </summary>
        public static ulong HashLayout(byte[] blob)
        {
            ulong h = 14695981039346656037UL;
            if (blob != null)
                foreach (byte b in blob) h = unchecked((h ^ b) * 1099511628211UL);
            return h;
        }
    }
}
