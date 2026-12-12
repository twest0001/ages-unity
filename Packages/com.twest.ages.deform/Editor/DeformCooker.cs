// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Cooks a DeformGraphAsset: flattens it into ages_deform_graph_desc, lets the
// library compile it, then writes one .compute per kernel and the program asset
// under Generated/ next to the graph.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Deform.Editor
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class DeformCooker
    {
        [MenuItem("Assets/AGES/Deform/Cook Graph", true)]
        static bool CanCook() => Selection.activeObject is DeformGraphAsset;

        [MenuItem("Assets/AGES/Deform/Cook Graph")]
        static void CookSelected() => Cook((DeformGraphAsset)Selection.activeObject);

        /// <summary>The flat arrays of a graph, plus the node names behind the diagnostic ids.</summary>
        sealed class Flat
        {
            public readonly List<byte> text = new List<byte>();
            public readonly List<AgesDeformGraph> graphs = new List<AgesDeformGraph>();
            public readonly List<AgesDeformNode> nodes = new List<AgesDeformNode>();
            public readonly List<AgesDeformPin> pins = new List<AgesDeformPin>();
            public readonly List<AgesDeformLink> links = new List<AgesDeformLink>();
            public readonly List<AgesDeformResource> resources = new List<AgesDeformResource>();
            public readonly List<AgesDeformVariable> variables = new List<AgesDeformVariable>();
            public readonly List<string> nodeNames = new List<string>();

            public (uint offset, uint length) Add(string s)
            {
                var bytes = Encoding.UTF8.GetBytes(s ?? "");
                uint offset = (uint)text.Count;
                text.AddRange(bytes);
                return (offset, (uint)bytes.Length);
            }
        }

        static Flat Flatten(DeformGraphAsset asset)
        {
            var flat = new Flat();
            var resourceIndex = new Dictionary<string, uint>();
            var variableIndex = new Dictionary<string, uint>();
            foreach (var r in asset.resources)
            {
                var item = new AgesDeformResource
                {
                    id = (uint)flat.resources.Count + 1,
                    type = (int)r.type,
                    flags = r.persistent ? AgesDeformH.AGES_DEFORM_RESOURCE_PERSISTENT : 0u,
                };
                (item.name_offset, item.name_length) = flat.Add(r.name);
                (item.domain_offset, item.domain_length) = flat.Add(r.domain);
                resourceIndex[r.name] = (uint)flat.resources.Count;
                flat.resources.Add(item);
            }
            foreach (var v in asset.variables)
            {
                var item = new AgesDeformVariable { name_id = AgesCore.NameId(v.name), type = (int)v.type };
                (item.name_offset, item.name_length) = flat.Add(v.name);
                bool integer = v.type == DeformGraphAsset.ValueType.Bool ||
                               (v.type >= DeformGraphAsset.ValueType.Int && v.type <= DeformGraphAsset.ValueType.UInt4);
                for (int i = 0; i < 16 && v.value != null && i < v.value.Length; i++)
                    item.value[i] = integer ? BitConverter.Int32BitsToSingle((int)v.value[i]) : v.value[i];
                variableIndex[v.name] = (uint)flat.variables.Count;
                flat.variables.Add(item);
            }

            foreach (var graph in asset.graphs)
            {
                int first = flat.nodes.Count;
                var nodeIndex = new Dictionary<string, int>();
                for (int i = 0; i < graph.nodes.Count; i++) nodeIndex[graph.nodes[i].name] = first + i;
                var pinIndex = new Dictionary<(string, string, bool), uint>();
                foreach (var n in graph.nodes)
                {
                    var node = new AgesDeformNode
                    {
                        id = (uint)flat.nodes.Count + 1,
                        kind = (int)n.kind,
                        di = (int)n.dataInterface,
                        first_pin = (uint)flat.pins.Count,
                        pin_count = (uint)n.pins.Count,
                        group_size_x = (uint)n.groupSize,
                        loop_count = (uint)n.loopCount,
                    };
                    (node.name_offset, node.name_length) = flat.Add(n.name);
                    (node.source_offset, node.source_length) = flat.Add(n.source);
                    (node.params_offset, node.params_length) = flat.Add(n.parameters);
                    (node.domain_offset, node.domain_length) = flat.Add(n.domain);
                    if (n.kind == DeformGraphAsset.NodeKind.Resource)
                        node.ref_index = Find(resourceIndex, n.reference, "resource");
                    if (n.kind == DeformGraphAsset.NodeKind.Variable)
                        node.ref_index = Find(variableIndex, n.reference, "variable");
                    if (n.kind == DeformGraphAsset.NodeKind.LoopEntry || n.kind == DeformGraphAsset.NodeKind.LoopReturn)
                        node.pair_node = nodeIndex.TryGetValue(n.pair, out var other) ? (uint)other : uint.MaxValue;
                    foreach (var p in n.pins)
                    {
                        var pin = new AgesDeformPin
                        {
                            id = (uint)flat.pins.Count + 1,
                            direction = p.output ? AgesDeformH.AGES_DEFORM_PIN_OUTPUT : AgesDeformH.AGES_DEFORM_PIN_INPUT,
                            type = (int)p.type,
                            flags = (uint)p.writeMode,
                        };
                        (pin.name_offset, pin.name_length) = flat.Add(p.name);
                        (pin.domain_offset, pin.domain_length) = flat.Add(p.domain);
                        pinIndex[(n.name, p.name, p.output)] = (uint)flat.pins.Count;
                        flat.pins.Add(pin);
                    }
                    flat.nodes.Add(node);
                    flat.nodeNames.Add(n.name);
                }
                foreach (var l in graph.links)
                {
                    if (!pinIndex.TryGetValue((l.fromNode, l.fromPin, true), out var from) ||
                        !pinIndex.TryGetValue((l.toNode, l.toPin, false), out var to))
                        throw new InvalidOperationException(
                            $"Link {l.fromNode}.{l.fromPin} -> {l.toNode}.{l.toPin} names a missing pin.");
                    flat.links.Add(new AgesDeformLink { from_pin = from, to_pin = to });
                }
                flat.graphs.Add(new AgesDeformGraph
                {
                    name_id = AgesCore.NameId(graph.name),
                    type = (int)graph.type,
                    first_node = (uint)first,
                    node_count = (uint)graph.nodes.Count,
                });
            }
            return flat;
        }

        static uint Find(Dictionary<string, uint> map, string name, string what)
        {
            if (map.TryGetValue(name, out var index)) return index;
            throw new InvalidOperationException($"No {what} named '{name}'.");
        }

        /// <summary>Hash of the graph's data, stored on the program it was cooked into.</summary>
        public static string SourceHash(DeformGraphAsset graph) =>
            Hash128.Compute(JsonUtility.ToJson(graph)).ToString();

        /// <summary>Where the cooked program of a graph lives.</summary>
        public static string ProgramPath(DeformGraphAsset graph)
        {
            string graphPath = AssetDatabase.GetAssetPath(graph);
            return $"{Path.GetDirectoryName(graphPath).Replace('\\', '/')}/Generated/{graph.name}.asset";
        }

        /// <summary>True when the graph has no cooked program yet, or its data changed since the last cook.</summary>
        public static bool IsStale(DeformGraphAsset graph)
        {
            var program = AssetDatabase.LoadAssetAtPath<DeformerProgramAsset>(ProgramPath(graph));
            return program == null || program.sourceHash != SourceHash(graph);
        }

        /// <summary>Cooks the graph. Returns null, with the diagnostics logged, if it has errors.</summary>
        public static DeformerProgramAsset Cook(DeformGraphAsset graph)
        {
            Deform.Open();
            byte[] blob = Compile(graph);
            return blob == null ? null : Write(graph, blob);
        }

        static byte[] Compile(DeformGraphAsset asset)
        {
            var flat = Flatten(asset);
            using var graphs = Native(flat.graphs);
            using var nodes = Native(flat.nodes);
            using var pins = Native(flat.pins);
            using var links = Native(flat.links);
            using var resources = Native(flat.resources);
            using var variables = Native(flat.variables);
            using var text = Native(flat.text);
            var desc = new AgesDeformGraphDesc
            {
                size = (uint)sizeof(AgesDeformGraphDesc),
                version = AgesDeformH.AGES_DEFORM_GRAPH_DESC_VERSION,
                graph_count = (uint)graphs.Length,
                node_count = (uint)nodes.Length,
                pin_count = (uint)pins.Length,
                link_count = (uint)links.Length,
                resource_count = (uint)resources.Length,
                variable_count = (uint)variables.Length,
                graphs = (AgesDeformGraph*)graphs.GetUnsafePtr(),
                nodes = (AgesDeformNode*)nodes.GetUnsafePtr(),
                pins = (AgesDeformPin*)pins.GetUnsafePtr(),
                links = (AgesDeformLink*)links.GetUnsafePtr(),
                resources = (AgesDeformResource*)resources.GetUnsafePtr(),
                variables = (AgesDeformVariable*)variables.GetUnsafePtr(),
                text = (byte*)text.GetUnsafePtr(),
                text_size = (ulong)text.Length,
            };
            ref var api = ref Deform.Handle.Api;
            void* ctx = Deform.Handle.Context;
            AgesDeformCooked cooked = default;
            int result = api.cook(ctx, &desc, &cooked);
            if (result != AgesDeformH.AGES_DEFORM_ERR_GRAPH) AgesCore.Check(result, "cook");
            try
            {
                Report(asset, flat, cooked);
                if (result != AgesAbiH.AGES_OK) return null;
                var stream = new MemoryStream();
                var pin = GCHandle.Alloc(stream);
                try
                {
                    var writer = new AgesWriter
                    {
                        user = (void*)GCHandle.ToIntPtr(pin),
                        write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)
                            (void*)Marshal.GetFunctionPointerForDelegate(s_Write),
                    };
                    AgesCore.Check(api.cooked_serialize(ctx, cooked, &writer), "cooked_serialize");
                    return stream.ToArray();
                }
                finally { pin.Free(); }
            }
            finally { api.cooked_destroy(ctx, cooked); }
        }

        static NativeArray<T> Native<T>(List<T> list) where T : unmanaged =>
            new NativeArray<T>(list.ToArray(), Allocator.Temp);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = WriteChunk;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int WriteChunk(void* user, void* data, ulong size)
        {
            var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
            stream.Write(new ReadOnlySpan<byte>(data, checked((int)size)));
            return AgesAbiH.AGES_OK;
        }

        static void Report(DeformGraphAsset asset, Flat flat, AgesDeformCooked cooked)
        {
            ref var api = ref Deform.Handle.Api;
            void* ctx = Deform.Handle.Context;
            uint count = 0;
            AgesCore.Check(api.cooked_get_diagnostics(ctx, cooked, null, 0, &count), "cooked_get_diagnostics");
            if (count == 0) return;
            using var list = new NativeArray<AgesDeformDiagnostic>((int)count, Allocator.Temp);
            var data = (AgesDeformDiagnostic*)list.GetUnsafePtr();
            AgesCore.Check(api.cooked_get_diagnostics(ctx, cooked, data, count, &count), "cooked_get_diagnostics");
            for (int i = 0; i < count; i++)
            {
                int at = (int)data[i].node_id - 1;
                string node = at >= 0 && at < flat.nodeNames.Count ? flat.nodeNames[at] + ": " : "";
                int length = 0;
                while (length < 104 && data[i].message[length] != 0) length++;
                string message = $"[ages] {asset.name}: {node}{Encoding.UTF8.GetString(data[i].message, length)}";
                if (data[i].severity == AgesDeformH.AGES_DEFORM_SEVERITY_ERROR) Debug.LogError(message, asset);
                else Debug.LogWarning(message, asset);
            }
        }

        static DeformerProgramAsset Write(DeformGraphAsset graph, byte[] blob)
        {
            string graphPath = AssetDatabase.GetAssetPath(graph);
            string folder = Path.Combine(Path.GetDirectoryName(graphPath), "Generated").Replace('\\', '/');
            Directory.CreateDirectory(folder);
            string guid = AssetDatabase.AssetPathToGUID(graphPath);
            // The high bit is kept clear for the id used only to read the kernels.
            ulong id = ulong.Parse(guid.Substring(0, 16), NumberStyles.HexNumber) & long.MaxValue;
            ulong temporary = id | 1UL << 63;

            ref var api = ref Deform.Handle.Api;
            void* ctx = Deform.Handle.Context;
            fixed (byte* data = blob)
                AgesCore.Check(api.program_register(ctx, temporary, data, (ulong)blob.Length), "program_register");
            var paths = new List<string>();
            try
            {
                AgesDeformProgramInfo info = default;
                AgesCore.Check(api.program_get_info(ctx, temporary, &info), "program_get_info");
                for (uint k = 0; k < info.kernel_count; k++)
                {
                    AgesDeformKernelInfo kernel = default;
                    AgesCore.Check(api.program_get_kernel(ctx, temporary, k, &kernel), "program_get_kernel");
                    string source = Encoding.UTF8.GetString(kernel.source, (int)kernel.source_length);
                    string path = $"{folder}/{graph.name}_k{k}.compute";
                    File.WriteAllText(path, $"#pragma kernel {DeformerProgramAsset.EntryPoint}\n{source}");
                    paths.Add(path);
                }
            }
            finally { api.program_unregister(ctx, temporary); }

            var shaders = new ComputeShader[paths.Count];
            for (int k = 0; k < paths.Count; k++)
            {
                AssetDatabase.ImportAsset(paths[k], ImportAssetOptions.ForceSynchronousImport);
                shaders[k] = AssetDatabase.LoadAssetAtPath<ComputeShader>(paths[k]);
                foreach (var message in ShaderUtil.GetComputeShaderMessages(shaders[k]))
                    Debug.LogError($"[ages] {paths[k]}({message.line}): {message.message}", graph);
            }

            string assetPath = $"{folder}/{graph.name}.asset";
            var program = AssetDatabase.LoadAssetAtPath<DeformerProgramAsset>(assetPath);
            bool created = program == null;
            if (created) program = ScriptableObject.CreateInstance<DeformerProgramAsset>();
            program.programId = id;
            program.blob = blob;
            program.sourceHash = SourceHash(graph);
            program.kernels = shaders;
            if (created) AssetDatabase.CreateAsset(program, assetPath);
            else EditorUtility.SetDirty(program);
            AssetDatabase.SaveAssets();
            return program;
        }
    }
}
