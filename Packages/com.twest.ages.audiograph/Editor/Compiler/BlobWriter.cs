// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>
    /// Writes an "AAGR" graph blob. It lays bytes out exactly as the native test
    /// builder (tests/blob_builder.hpp) does for the same sequence of calls:
    /// strings in call order, literals never shared.
    /// </summary>
    internal sealed class BlobWriter
    {
        internal struct Node
        {
            public ulong uid;
            public uint opKind, opVersion, configLiteral, nameStr;
            public AgesAgBindingDef[] bindings;
        }

        readonly List<Node> _nodes = new List<Node>();
        readonly List<AgesAgInputDef> _inputs = new List<AgesAgInputDef>();
        readonly List<AgesAgOutputDef> _outputs = new List<AgesAgOutputDef>();
        readonly List<AgesAgLiteralDef> _literals = new List<AgesAgLiteralDef>();
        readonly List<byte> _literalData = new List<byte>();
        readonly List<AgesAgOrderDef> _orders = new List<AgesAgOrderDef>();
        readonly List<AgesAgVariableDef> _variables = new List<AgesAgVariableDef>();
        readonly List<byte> _strings = new List<byte> { 0 };

        public uint AddString(string s)
        {
            if (string.IsNullOrEmpty(s)) return 0;
            uint at = (uint)_strings.Count;
            _strings.AddRange(Encoding.UTF8.GetBytes(s));
            _strings.Add(0);
            return at;
        }

        public uint Literal(int type, ulong bits, uint count = 1)
        {
            _literals.Add(new AgesAgLiteralDef { type = type, count = count, bits = bits });
            return (uint)_literals.Count - 1;
        }

        public uint ArrayLiteral(int elementType, byte[] elements, int count)
        {
            Align(_literalData);
            ulong at = (ulong)_literalData.Count;
            _literalData.AddRange(elements);
            return Literal(elementType | AgesAudiographH.AGES_AG_TYPE_ARRAY, at, (uint)count);
        }

        public int AddNode(ulong uid, uint opKind, uint opVersion, int inputCount, string debugName)
        {
            _nodes.Add(new Node
            {
                uid = uid, opKind = opKind, opVersion = opVersion,
                configLiteral = AgesAudiographH.AGES_AG_NONE,
                nameStr = AddString(debugName),
                bindings = new AgesAgBindingDef[inputCount], // all AGES_AG_BIND_DEFAULT
            });
            return _nodes.Count - 1;
        }

        public void Config(int node, uint literal)
        {
            var n = _nodes[node];
            n.configLiteral = literal;
            _nodes[node] = n;
        }

        public static AgesAgBindingDef Edge(int node, int output) => new AgesAgBindingDef
            { kind = AgesAudiographH.AGES_AG_BIND_EDGE, a = (uint)node, b = (uint)output };
        public static AgesAgBindingDef FromLiteral(uint literal) => new AgesAgBindingDef
            { kind = AgesAudiographH.AGES_AG_BIND_LITERAL, a = literal };
        public static AgesAgBindingDef FromInput(int input) => new AgesAgBindingDef
            { kind = AgesAudiographH.AGES_AG_BIND_INPUT, a = (uint)input };

        public void Bind(int node, int input, AgesAgBindingDef binding) => _nodes[node].bindings[input] = binding;

        public int AddInput(string name, int type, uint enumId, uint role, uint flags, uint defaultLiteral,
                            uint arrayCapacity)
        {
            _inputs.Add(new AgesAgInputDef
            {
                name_id = AgesCore.NameId(name), name_str = AddString(name), type = type, enum_id = enumId,
                role = role, flags = flags, default_literal = defaultLiteral, array_capacity = arrayCapacity,
            });
            return _inputs.Count - 1;
        }

        public int AddOutput(string name, int type, uint role, uint flags)
        {
            _outputs.Add(new AgesAgOutputDef
            {
                name_id = AgesCore.NameId(name), name_str = AddString(name), type = type, role = role, flags = flags,
            });
            return _outputs.Count - 1;
        }

        public void OutputSource(int output, AgesAgBindingDef source)
        {
            var o = _outputs[output];
            o.source = source;
            _outputs[output] = o;
        }

        public void AddVariable(int type, uint enumId, uint defaultLiteral, uint arrayCapacity) =>
            _variables.Add(new AgesAgVariableDef
            {
                type = type, enum_id = enumId, default_literal = defaultLiteral, array_capacity = arrayCapacity,
            });

        public void Order(int before, int after) =>
            _orders.Add(new AgesAgOrderDef { before = (uint)before, after = (uint)after });

        public unsafe byte[] Finish(uint layout)
        {
            var bindings = new List<AgesAgBindingDef>();
            var nodes = new AgesAgNodeDef[_nodes.Count];
            for (int i = 0; i < _nodes.Count; i++)
            {
                var n = _nodes[i];
                nodes[i] = new AgesAgNodeDef
                {
                    uid = n.uid, op_kind = n.opKind, op_version = n.opVersion,
                    binding_begin = (uint)bindings.Count, binding_count = (uint)n.bindings.Length,
                    config_literal = n.configLiteral, name_str = n.nameStr,
                };
                bindings.AddRange(n.bindings);
            }
            var data = new List<byte>(_literalData);
            Align(data);

            var stream = new MemoryStream();
            stream.SetLength(sizeof(AgesAgGraphHeader));
            stream.Position = stream.Length;
            Section<AgesAgNodeDef>(stream, nodes);
            Section<AgesAgBindingDef>(stream, bindings.ToArray());
            Section<AgesAgInputDef>(stream, _inputs.ToArray());
            Section<AgesAgOutputDef>(stream, _outputs.ToArray());
            Section<AgesAgLiteralDef>(stream, _literals.ToArray());
            Section<byte>(stream, data.ToArray());
            Section<AgesAgOrderDef>(stream, _orders.ToArray());
            Section<AgesAgVariableDef>(stream, _variables.ToArray());
            Section<byte>(stream, _strings.ToArray());
            byte[] blob = stream.ToArray();

            uint channels = 0;
            foreach (var o in _outputs)
                if (o.role >= AgesAudiographH.AGES_AG_ROLE_CHANNEL0) channels++;

            ulong hash = 14695981039346656037ul;
            for (int i = sizeof(AgesAgGraphHeader); i < blob.Length; i++)
                hash = unchecked((hash ^ blob[i]) * 1099511628211ul);

            var header = new AgesAgGraphHeader
            {
                magic = AgesAudiographH.AGES_AG_GRAPH_MAGIC,
                version = AgesAudiographH.AGES_AG_GRAPH_VERSION,
                header_size = (uint)sizeof(AgesAgGraphHeader),
                total_size = (uint)blob.Length,
                content_hash = hash,
                node_count = (uint)nodes.Length,
                binding_count = (uint)bindings.Count,
                input_count = (uint)_inputs.Count,
                output_count = (uint)_outputs.Count,
                literal_count = (uint)_literals.Count,
                literal_bytes = (uint)data.Count,
                order_count = (uint)_orders.Count,
                variable_count = (uint)_variables.Count,
                string_bytes = (uint)_strings.Count,
                layout = layout,
                channels = channels,
            };
            fixed (byte* p = blob) *(AgesAgGraphHeader*)p = header;
            return blob;
        }

        static void Align(List<byte> bytes)
        {
            while (bytes.Count % 8 != 0) bytes.Add(0);
        }

        static void Section<T>(MemoryStream stream, T[] items) where T : unmanaged
        {
            while (stream.Length % 8 != 0) stream.WriteByte(0);
            stream.Write(MemoryMarshal.AsBytes(items.AsSpan()));
        }
    }
}
