// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;

namespace Ages.Audiograph.EditorTools
{
    public sealed class OpVertexEntry
    {
        public string name, displayName, description;
        public uint nameId;
        public int type;
        public uint enumId;
        public uint flags;
        public ulong defaultBits;
        public bool IsConstructor => (flags & AgesAudiographH.AGES_AG_VERTEX_CONSTRUCTOR) != 0;
        public bool IsAdvanced => (flags & AgesAudiographH.AGES_AG_VERTEX_ADVANCED) != 0;
    }

    public sealed class OpEntry
    {
        public string name, baseName, variant, displayName, category, description;
        public uint kindId, opVersion, flags;
        public readonly List<OpVertexEntry> inputs = new List<OpVertexEntry>();
        public readonly List<OpVertexEntry> outputs = new List<OpVertexEntry>();

        public int Input(string vertex) => inputs.FindIndex(v => v.name == vertex);
        public int Output(string vertex) => outputs.FindIndex(v => v.name == vertex);
    }

    public sealed class EnumValue
    {
        public int value;
        public string name, displayName;
    }

    /// <summary>
    /// The node catalogue of the loaded library, the single source of truth for
    /// ports, types, defaults and tooltips. Reread after a hot swap.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class OpCatalog
    {
        static OpCatalog s_Current;
        static uint s_Generation;

        public IReadOnlyList<OpEntry> Ops => _ops;
        readonly List<OpEntry> _ops = new List<OpEntry>();
        readonly Dictionary<string, OpEntry> _byName = new Dictionary<string, OpEntry>();
        readonly Dictionary<uint, List<EnumValue>> _enums = new Dictionary<uint, List<EnumValue>>();

        public OpEntry Find(string opName) => opName != null && _byName.TryGetValue(opName, out var op) ? op : null;

        /// <summary>The catalogue of the library loaded in the editor (loaded now if needed).</summary>
        public static OpCatalog Current
        {
            get
            {
                var handle = AudioGraphSystem.Open();
                if (s_Current == null || s_Generation != handle.Generation)
                {
                    s_Current = new OpCatalog(handle);
                    s_Generation = handle.Generation;
                }
                return s_Current;
            }
        }

        public IReadOnlyList<EnumValue> Enum(uint enumId)
        {
            if (_enums.TryGetValue(enumId, out var list)) return list;
            list = new List<EnumValue>();
            var handle = AudioGraphSystem.Open();
            var entries = stackalloc AgesAgEnumEntry[64];
            uint total = 0;
            for (uint first = 0; first == 0 || first < total; first += 64)
            {
                if (handle.Api.enum_entries(handle.Context, enumId, first, 64, entries, &total) < 0) break;
                for (int i = 0; i < Math.Min(64u, total - first); i++)
                    list.Add(new EnumValue
                    {
                        value = entries[i].value,
                        name = AgesCore.FromUtf8(entries[i].name),
                        displayName = AgesCore.FromUtf8(entries[i].display_name),
                    });
                if (total == 0) break;
            }
            _enums[enumId] = list;
            return list;
        }

        OpCatalog(SystemHandle<AgesAgApi> handle)
        {
            uint count = 0;
            AgesCore.Check(handle.Api.op_count(handle.Context, &count), "op_count");
            for (uint i = 0; i < count; i++)
            {
                var info = new AgesAgOpInfo
                {
                    size = (uint)sizeof(AgesAgOpInfo), version = AgesAudiographH.AGES_AG_OP_INFO_VERSION,
                };
                AgesCore.Check(handle.Api.op_info(handle.Context, i, &info), "op_info");
                var op = new OpEntry
                {
                    name = AgesCore.FromUtf8(info.name),
                    baseName = AgesCore.FromUtf8(info.base_name),
                    variant = AgesCore.FromUtf8(info.variant),
                    displayName = AgesCore.FromUtf8(info.display_name),
                    category = AgesCore.FromUtf8(info.category),
                    description = AgesCore.FromUtf8(info.description),
                    kindId = info.kind_id,
                    opVersion = info.op_version,
                    flags = info.flags,
                };
                for (uint v = 0; v < info.input_count; v++)
                    op.inputs.Add(Vertex(handle, i, AgesAudiographH.AGES_AG_SIDE_INPUT, v));
                for (uint v = 0; v < info.output_count; v++)
                    op.outputs.Add(Vertex(handle, i, AgesAudiographH.AGES_AG_SIDE_OUTPUT, v));
                _ops.Add(op);
                _byName[op.name] = op;
            }
        }

        static OpVertexEntry Vertex(SystemHandle<AgesAgApi> handle, uint op, int side, uint index)
        {
            var info = new AgesAgOpVertexInfo
            {
                size = (uint)sizeof(AgesAgOpVertexInfo), version = AgesAudiographH.AGES_AG_OP_VERTEX_INFO_VERSION,
            };
            AgesCore.Check(handle.Api.op_vertex(handle.Context, op, side, index, &info), "op_vertex");
            return new OpVertexEntry
            {
                name = AgesCore.FromUtf8(info.name),
                displayName = AgesCore.FromUtf8(info.display_name),
                description = AgesCore.FromUtf8(info.description),
                nameId = info.name_id,
                type = info.type,
                enumId = info.enum_id,
                flags = info.flags,
                defaultBits = info.default_bits,
            };
        }
    }
}
