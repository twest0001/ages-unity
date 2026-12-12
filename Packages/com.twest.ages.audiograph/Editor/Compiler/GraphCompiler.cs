// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using UnityEditor;

namespace Ages.Audiograph.EditorTools
{
    public sealed class CompileResult
    {
        public byte[] blob;
        public GraphVertex[] inputs = Array.Empty<GraphVertex>();
        public GraphVertex[] outputs = Array.Empty<GraphVertex>();
        public int channels, layout;
        public bool oneShot;
        public AgesAudioBuffer[] buffers = Array.Empty<AgesAudioBuffer>();
        public readonly List<GraphDiagnostic> diagnostics = new List<GraphDiagnostic>();

        public bool Ok => blob != null && !diagnostics.Exists(d => d.Severity == DiagnosticSeverity.Error);

        public void Apply(AgesAudioGraph asset, ulong id) =>
            asset.Set(id, blob, inputs, outputs, channels, layout, oneShot, buffers);

        internal void Error(string subject, string message) =>
            diagnostics.Add(new GraphDiagnostic(DiagnosticSeverity.Error, subject, message));

        internal void Warning(string subject, string message) =>
            diagnostics.Add(new GraphDiagnostic(DiagnosticSeverity.Warning, subject, message));
    }

    /// <summary>
    /// GraphDocument to "AAGR" blob, in one fixed order: graph inputs (default
    /// literal first), nodes (their inputs in catalogue order), variables, graph
    /// outputs, order edges. The same document always gives the same bytes.
    /// </summary>
    public sealed class GraphCompiler
    {
        static readonly string[] LayoutNames = { "None", "Mono", "Stereo", "Quad", "5.1", "7.1" };
        static readonly int[] LayoutChannels = { 0, 1, 2, 4, 6, 8 };
        static readonly string[] TypeNames =
            { null, "Audio", "Trigger", "Float", "Int32", "Bool", "Time", "Enum", "Buffer", "String" };

        sealed class NodeInfo
        {
            public DocNode doc;
            public OpEntry op;
            public int index;
        }

        readonly GraphDocument _doc;
        readonly OpCatalog _catalog;
        readonly BlobWriter _blob = new BlobWriter();
        readonly CompileResult _result = new CompileResult();
        readonly Dictionary<string, NodeInfo> _nodes = new Dictionary<string, NodeInfo>();
        readonly List<NodeInfo> _nodeList = new List<NodeInfo>();
        readonly Dictionary<string, int> _inputIndex = new Dictionary<string, int>();
        readonly List<GraphVertex> _inputs = new List<GraphVertex>();
        readonly List<GraphVertex> _outputs = new List<GraphVertex>();
        readonly Dictionary<string, int> _variableIndex = new Dictionary<string, int>();
        readonly List<AgesAudioBuffer> _buffers = new List<AgesAudioBuffer>();
        readonly List<(int before, int after)> _edges = new List<(int, int)>();

        GraphCompiler(GraphDocument doc, OpCatalog catalog)
        {
            _doc = doc;
            _catalog = catalog;
        }

        public static CompileResult Compile(GraphDocument doc, OpCatalog catalog)
        {
            var c = new GraphCompiler(doc, catalog);
            c.Run();
            return c._result;
        }

        public static string TypeName(int type)
        {
            int element = type & ~AgesAudiographH.AGES_AG_TYPE_ARRAY;
            string name = element > 0 && element < TypeNames.Length ? TypeNames[element] : "None";
            return (type & AgesAudiographH.AGES_AG_TYPE_ARRAY) != 0 ? name + "[]" : name;
        }

        public static int ParseType(string text)
        {
            if (string.IsNullOrEmpty(text)) return 0;
            bool array = text.EndsWith("[]", StringComparison.Ordinal);
            if (array) text = text.Substring(0, text.Length - 2);
            int type = Array.IndexOf(TypeNames, text);
            if (type <= 0) return 0;
            return array ? type | AgesAudiographH.AGES_AG_TYPE_ARRAY : type;
        }

        public static uint ParseRole(string text)
        {
            if (string.IsNullOrEmpty(text) || text == "None") return AgesAudiographH.AGES_AG_ROLE_NONE;
            switch (text)
            {
                case "Play": return AgesAudiographH.AGES_AG_ROLE_PLAY;
                case "Finished": return AgesAudiographH.AGES_AG_ROLE_FINISHED;
                case "Azimuth": return AgesAudiographH.AGES_AG_ROLE_AZIMUTH;
                case "Elevation": return AgesAudiographH.AGES_AG_ROLE_ELEVATION;
                case "Distance": return AgesAudiographH.AGES_AG_ROLE_DISTANCE;
            }
            if (text.StartsWith("Channel", StringComparison.Ordinal) &&
                uint.TryParse(text.Substring(7), NumberStyles.None, CultureInfo.InvariantCulture, out uint n) &&
                n < AgesAudiographH.AGES_AG_MAX_CHANNELS)
                return (uint)AgesAudiographH.AGES_AG_ROLE_CHANNEL0 + n;
            return uint.MaxValue;
        }

        void Run()
        {
            IndexNodes();
            Variables(false);
            Inputs();
            Nodes();
            Variables(true);
            Outputs();
            Order();
            uint layout = Layout();
            Cycles();
            if (_result.diagnostics.Exists(d => d.Severity == DiagnosticSeverity.Error)) return;

            _result.blob = _blob.Finish(layout);
            _result.inputs = _inputs.ToArray();
            _result.outputs = _outputs.ToArray();
            _result.layout = (int)layout;
            _result.channels = LayoutChannels[layout];
            _result.buffers = _buffers.ToArray();
        }

        void IndexNodes()
        {
            for (int i = 0; i < _doc.nodes.Count; i++)
            {
                var node = _doc.nodes[i];
                var info = new NodeInfo { doc = node, index = i, op = _catalog.Find(node.op) };
                if (string.IsNullOrEmpty(node.id)) _result.Error(node.op, "node without an id");
                else if (!_nodes.TryAdd(node.id, info)) _result.Error(node.id, "two nodes share this id");
                if (info.op == null) _result.Error(node.id, $"unknown node type '{node.op}'");
                _nodeList.Add(info);
            }
        }

        // Called twice: first to index names (nodes refer to variables), then to emit,
        // so that variable default literals follow the nodes' literals.
        void Variables(bool emit)
        {
            for (int i = 0; i < _doc.variables.Count; i++)
            {
                var v = _doc.variables[i];
                int type = ParseType(v.type);
                if (!emit)
                {
                    if (!_variableIndex.TryAdd(v.name ?? "", i)) _result.Error(v.name, "two variables share this name");
                    if (type == 0 || (type & 0xFF) >= AgesAudiographH.AGES_AG_TYPE_ENUM)
                        _result.Error(v.name, $"a variable cannot be of type '{v.type}'");
                    continue;
                }
                uint literal = AgesAudiographH.AGES_AG_NONE;
                int count = 0;
                if (!string.IsNullOrEmpty(v.value) && type != 0)
                    literal = Literal(type, 0, v.value, null, v.name, out count);
                _blob.AddVariable(type, 0, literal, (uint)(IsArray(type) ? Math.Max(v.capacity, count) : 0));
            }
        }

        void Inputs()
        {
            var roles = new HashSet<uint>();
            foreach (var input in _doc.inputs)
            {
                int type = ParseType(input.type);
                if (string.IsNullOrEmpty(input.name)) _result.Error(null, "a graph input has no name");
                if (type == 0 || type == AgesAudiographH.AGES_AG_TYPE_AUDIO)
                    _result.Error(input.name, $"a graph input cannot be of type '{input.type}'");
                if (!_inputIndex.TryAdd(input.name ?? "", _inputs.Count))
                    _result.Error(input.name, "two graph inputs share this name");

                uint role = ParseRole(input.role);
                if (role != AgesAudiographH.AGES_AG_ROLE_NONE)
                {
                    bool fits = role == AgesAudiographH.AGES_AG_ROLE_PLAY
                        ? type == AgesAudiographH.AGES_AG_TYPE_TRIGGER
                        : (role == AgesAudiographH.AGES_AG_ROLE_AZIMUTH ||
                           role == AgesAudiographH.AGES_AG_ROLE_ELEVATION ||
                           role == AgesAudiographH.AGES_AG_ROLE_DISTANCE) && type == AgesAudiographH.AGES_AG_TYPE_FLOAT;
                    if (!fits) _result.Error(input.name, $"role '{input.role}' does not fit a {input.type} input");
                    if (!roles.Add(role)) _result.Error(input.name, $"role '{input.role}' is already taken");
                }

                uint enumId = (type & 0xFF) == AgesAudiographH.AGES_AG_TYPE_ENUM ? InferEnum(input.name) : 0;
                if ((type & 0xFF) == AgesAudiographH.AGES_AG_TYPE_ENUM && enumId == 0)
                    _result.Error(input.name, "connect this enum input to a node, so that its values are known");

                uint flags = 0;
                if (input.constructor || type == AgesAudiographH.AGES_AG_TYPE_STRING)
                    flags |= AgesAudiographH.AGES_AG_VERTEX_CONSTRUCTOR;
                if (input.isPrivate) flags |= AgesAudiographH.AGES_AG_VERTEX_PRIVATE;

                uint literal = AgesAudiographH.AGES_AG_NONE;
                int count = 0;
                long bits = 0;
                if (type != 0 && (!string.IsNullOrEmpty(input.value) || input.buffer != null))
                {
                    literal = Literal(type, enumId, input.value, input.buffer, input.name, out count);
                    if (!IsArray(type) && type != AgesAudiographH.AGES_AG_TYPE_STRING) bits = _lastBits;
                }

                uint capacity = (uint)(IsArray(type) ? Math.Max(input.capacity, count) : 0);
                _blob.AddInput(input.name, type, enumId, role, flags, literal, capacity);
                _inputs.Add(new GraphVertex
                    { name = input.name, type = type, enumId = enumId, role = role, flags = flags, defaultBits = bits });
            }
        }

        uint InferEnum(string inputName)
        {
            foreach (var node in _nodeList)
            {
                if (node.op == null) continue;
                foreach (var pin in node.doc.pins)
                {
                    if (pin.input != inputName) continue;
                    int vertex = node.op.Input(pin.name);
                    if (vertex >= 0 && node.op.inputs[vertex].enumId != 0) return node.op.inputs[vertex].enumId;
                }
            }
            return 0;
        }

        void Nodes()
        {
            var uids = new HashSet<ulong>();
            foreach (var node in _nodeList)
            {
                var doc = node.doc;
                var op = node.op;
                ulong uid = doc.uid != 0 ? unchecked((ulong)doc.uid) : 1000ul + (ulong)node.index;
                if (!uids.Add(uid)) _result.Error(doc.id, "two nodes share a unique id");
                if (op == null)
                {
                    _blob.AddNode(uid, 0, 0, 0, doc.name);
                    continue;
                }
                _blob.AddNode(uid, op.kindId, op.opVersion, op.inputs.Count, doc.name);
                VariableConfig(node);

                var set = new Dictionary<string, DocPin>();
                foreach (var pin in doc.pins)
                {
                    if (op.Input(pin.name) < 0) _result.Error(doc.id, $"{op.displayName} has no input '{pin.name}'");
                    else if (!set.TryAdd(pin.name, pin)) _result.Error(doc.id, $"input '{pin.name}' is set twice");
                }

                for (int i = 0; i < op.inputs.Count; i++)
                {
                    var vertex = op.inputs[i];
                    if (!set.TryGetValue(vertex.name, out var pin)) continue;
                    string subject = doc.id;
                    bool constructor = (vertex.flags & AgesAudiographH.AGES_AG_VERTEX_CONSTRUCTOR) != 0;
                    if (!string.IsNullOrEmpty(pin.from))
                    {
                        if (constructor) _result.Error(subject, $"'{vertex.name}' takes a value, not a connection");
                        if (!Source(pin.from, vertex.type, vertex.enumId, subject, out int src, out int output))
                            continue;
                        _blob.Bind(node.index, i, BlobWriter.Edge(src, output));
                        _edges.Add((src, node.index));
                    }
                    else if (!string.IsNullOrEmpty(pin.input))
                    {
                        if (!GraphInput(pin.input, vertex.type, vertex.enumId, subject, out int graphInput)) continue;
                        if (constructor &&
                            (_inputs[graphInput].flags & AgesAudiographH.AGES_AG_VERTEX_CONSTRUCTOR) == 0)
                            _result.Error(subject,
                                $"'{vertex.name}' needs a constructor graph input, '{pin.input}' is not one");
                        _blob.Bind(node.index, i, BlobWriter.FromInput(graphInput));
                    }
                    else
                    {
                        if (vertex.type == AgesAudiographH.AGES_AG_TYPE_AUDIO)
                        {
                            _result.Error(subject, $"audio input '{vertex.name}' cannot hold a value");
                            continue;
                        }
                        uint literal = Literal(vertex.type, vertex.enumId, pin.value, pin.buffer,
                            $"{doc.id}.{vertex.name}", out _);
                        _blob.Bind(node.index, i, BlobWriter.FromLiteral(literal));
                    }
                }
            }
        }

        static bool IsVariableOp(string op) => op != null && op.StartsWith("ages.var.", StringComparison.Ordinal);

        void VariableConfig(NodeInfo node)
        {
            if (!IsVariableOp(node.op.name)) return;
            if (string.IsNullOrEmpty(node.doc.variable) || !_variableIndex.TryGetValue(node.doc.variable, out int index))
            {
                _result.Error(node.doc.id, $"unknown variable '{node.doc.variable}'");
                return;
            }
            var value = node.op.outputs.Count > 0 ? node.op.outputs[0] : node.op.inputs[0];
            if (ParseType(_doc.variables[index].type) != value.type)
                _result.Error(node.doc.id,
                    $"variable '{node.doc.variable}' is {_doc.variables[index].type}, the node is {TypeName(value.type)}");
            _blob.Config(node.index, _blob.Literal(AgesAudiographH.AGES_AG_TYPE_INT32, (uint)index));
        }

        bool Source(string from, int type, uint enumId, string subject, out int node, out int output)
        {
            node = output = -1;
            int dot = from.LastIndexOf('.');
            if (dot <= 0 || !_nodes.TryGetValue(from.Substring(0, dot), out var source))
            {
                _result.Error(subject, $"connection from unknown node '{from}'");
                return false;
            }
            if (source.op == null) return false; // already reported
            string name = from.Substring(dot + 1);
            int vertex = source.op.Output(name);
            if (vertex < 0)
            {
                _result.Error(subject, $"{source.op.displayName} has no output '{name}'");
                return false;
            }
            var o = source.op.outputs[vertex];
            if (o.type != type || (enumId != 0 && o.enumId != enumId))
            {
                _result.Error(subject, $"cannot connect {TypeName(o.type)} '{from}' to {TypeName(type)}");
                return false;
            }
            node = source.index;
            output = vertex;
            return true;
        }

        bool GraphInput(string name, int type, uint enumId, string subject, out int index)
        {
            if (!_inputIndex.TryGetValue(name, out index))
            {
                _result.Error(subject, $"unknown graph input '{name}'");
                return false;
            }
            var input = _inputs[index];
            if (input.type != type || (enumId != 0 && input.enumId != enumId))
            {
                _result.Error(subject,
                    $"cannot connect {TypeName(input.type)} graph input '{name}' to {TypeName(type)}");
                return false;
            }
            return true;
        }

        void Outputs()
        {
            var names = new HashSet<string>();
            var roles = new HashSet<uint>();
            foreach (var output in _doc.outputs)
            {
                int type = ParseType(output.type);
                if (string.IsNullOrEmpty(output.name)) _result.Error(null, "a graph output has no name");
                if (type == 0 || type == AgesAudiographH.AGES_AG_TYPE_STRING)
                    _result.Error(output.name, $"a graph output cannot be of type '{output.type}'");
                if (!names.Add(output.name ?? "")) _result.Error(output.name, "two graph outputs share this name");

                uint role = ParseRole(output.role);
                if (role != AgesAudiographH.AGES_AG_ROLE_NONE)
                {
                    bool channel = role >= AgesAudiographH.AGES_AG_ROLE_CHANNEL0 && role != uint.MaxValue;
                    bool fits = channel ? type == AgesAudiographH.AGES_AG_TYPE_AUDIO
                        : role == AgesAudiographH.AGES_AG_ROLE_FINISHED &&
                          type == AgesAudiographH.AGES_AG_TYPE_TRIGGER;
                    if (!fits) _result.Error(output.name, $"role '{output.role}' does not fit a {output.type} output");
                    if (!roles.Add(role)) _result.Error(output.name, $"role '{output.role}' is already taken");
                    if (role == AgesAudiographH.AGES_AG_ROLE_FINISHED) _result.oneShot = true;
                }

                uint flags = 0;
                if (output.watch)
                {
                    if (IsArray(type) || type == AgesAudiographH.AGES_AG_TYPE_AUDIO ||
                        type == AgesAudiographH.AGES_AG_TYPE_TRIGGER)
                        _result.Warning(output.name, "only scalar values can be watched");
                    else flags = AgesAudiographH.AGES_AG_VERTEX_WATCH;
                }

                int index = _blob.AddOutput(output.name, type, role, flags);
                _outputs.Add(new GraphVertex { name = output.name, type = type, role = role, flags = flags });

                if (!string.IsNullOrEmpty(output.from))
                {
                    if (Source(output.from, type, 0, output.name, out int node, out int vertex))
                        _blob.OutputSource(index, BlobWriter.Edge(node, vertex));
                }
                else if (!string.IsNullOrEmpty(output.input))
                {
                    if (GraphInput(output.input, type, 0, output.name, out int graphInput))
                        _blob.OutputSource(index, BlobWriter.FromInput(graphInput));
                }
                else if (type == AgesAudiographH.AGES_AG_TYPE_AUDIO)
                    _result.Error(output.name, "connect this audio output");
                else if (type != 0)
                    _blob.OutputSource(index, BlobWriter.FromLiteral(
                        Literal(type, 0, string.IsNullOrEmpty(output.value) ? Zero(type) : output.value, null,
                            output.name, out _)));
            }
        }

        static string Zero(int type) =>
            IsArray(type) ? "" : type == AgesAudiographH.AGES_AG_TYPE_BOOL ||
                                 type == AgesAudiographH.AGES_AG_TYPE_TRIGGER ? "false" : "0";

        void Order()
        {
            foreach (var edge in _doc.order)
            {
                if (!_nodes.TryGetValue(edge.before ?? "", out var before) ||
                    !_nodes.TryGetValue(edge.after ?? "", out var after) || before == after)
                {
                    _result.Error(edge.before, $"bad execution order edge '{edge.before}' -> '{edge.after}'");
                    continue;
                }
                AddOrder(before.index, after.index);
            }

            // Delayed reads see last block's value, so they run before the write; plain reads run after it.
            foreach (var write in _nodeList)
            {
                if (write.op == null || !write.op.name.StartsWith("ages.var.set.", StringComparison.Ordinal)) continue;
                foreach (var read in _nodeList)
                {
                    if (read.op == null || read.doc.variable != write.doc.variable) continue;
                    if (read.op.name.StartsWith("ages.var.get_delayed.", StringComparison.Ordinal))
                        AddOrder(read.index, write.index);
                    else if (read.op.name.StartsWith("ages.var.get.", StringComparison.Ordinal))
                        AddOrder(write.index, read.index);
                }
            }
        }

        void AddOrder(int before, int after)
        {
            _blob.Order(before, after);
            _edges.Add((before, after));
        }

        uint Layout()
        {
            int channels = 0;
            uint mask = 0;
            foreach (var output in _outputs)
            {
                if (output.role < AgesAudiographH.AGES_AG_ROLE_CHANNEL0 || output.role == uint.MaxValue) continue;
                channels++;
                mask |= 1u << (int)(output.role - AgesAudiographH.AGES_AG_ROLE_CHANNEL0);
            }

            int layout = string.IsNullOrEmpty(_doc.layout)
                ? Array.IndexOf(LayoutChannels, channels)
                : Array.IndexOf(LayoutNames, _doc.layout);
            if (layout < 0 || LayoutChannels[layout] != channels || mask != (1u << channels) - 1u)
            {
                _result.Error(null, string.IsNullOrEmpty(_doc.layout)
                    ? $"{channels} channel outputs do not make a layout (1, 2, 4, 6 or 8, numbered from Channel0)"
                    : $"layout '{_doc.layout}' does not match the {channels} channel outputs");
                return 0;
            }
            return (uint)layout;
        }

        void Cycles()
        {
            var pending = new int[_nodeList.Count];
            var next = new List<int>[_nodeList.Count];
            foreach (var (before, after) in _edges)
            {
                (next[before] ??= new List<int>()).Add(after);
                pending[after]++;
            }
            var ready = new Stack<int>();
            for (int i = 0; i < pending.Length; i++)
                if (pending[i] == 0) ready.Push(i);
            int done = 0;
            while (ready.Count > 0)
            {
                int n = ready.Pop();
                done++;
                if (next[n] == null) continue;
                foreach (int m in next[n])
                    if (--pending[m] == 0) ready.Push(m);
            }
            if (done == pending.Length) return;
            for (int i = 0; i < pending.Length; i++)
                if (pending[i] > 0)
                    _result.Error(_nodeList[i].doc.id,
                        "this node is in a feedback loop; break it with a delayed variable read");
        }

        static bool IsArray(int type) => (type & AgesAudiographH.AGES_AG_TYPE_ARRAY) != 0;

        long _lastBits;

        uint Literal(int type, uint enumId, string text, AgesAudioBuffer buffer, string subject, out int count)
        {
            text ??= "";
            if (!IsArray(type))
            {
                count = 1;
                ulong bits;
                if (type == AgesAudiographH.AGES_AG_TYPE_STRING) bits = _blob.AddString(text);
                else bits = Scalar(type, enumId, text, buffer, subject);
                _lastBits = unchecked((long)bits);
                return _blob.Literal(type, bits);
            }

            int element = type & ~AgesAudiographH.AGES_AG_TYPE_ARRAY;
            string[] parts = text.Length == 0 ? Array.Empty<string>() : text.Split(',');
            int size = element == AgesAudiographH.AGES_AG_TYPE_TIME ||
                       element == AgesAudiographH.AGES_AG_TYPE_BUFFER ? 8 : 4;
            count = parts.Length;
            if (count > AgesAudiographH.AGES_AG_MAX_ARRAY)
            {
                _result.Error(subject, $"an array holds at most {AgesAudiographH.AGES_AG_MAX_ARRAY} elements");
                count = 0;
            }
            var bytes = new byte[count * size];
            for (int i = 0; i < count; i++)
            {
                ulong bits = Scalar(element, enumId, parts[i].Trim(), null, subject);
                for (int b = 0; b < size; b++) bytes[i * size + b] = (byte)(bits >> (8 * b));
            }
            return _blob.ArrayLiteral(element, bytes, count);
        }

        ulong Scalar(int type, uint enumId, string text, AgesAudioBuffer buffer, string subject)
        {
            var inv = CultureInfo.InvariantCulture;
            switch (type)
            {
                case AgesAudiographH.AGES_AG_TYPE_FLOAT:
                    if (float.TryParse(text, NumberStyles.Float, inv, out float f))
                        return (uint)BitConverter.SingleToInt32Bits(f);
                    break;
                case AgesAudiographH.AGES_AG_TYPE_INT32:
                    if (int.TryParse(text, NumberStyles.Integer, inv, out int n)) return unchecked((uint)n);
                    break;
                case AgesAudiographH.AGES_AG_TYPE_BOOL:
                case AgesAudiographH.AGES_AG_TYPE_TRIGGER:
                    if (text == "true" || text == "True" || text == "1") return 1;
                    if (text == "false" || text == "False" || text == "0") return 0;
                    break;
                case AgesAudiographH.AGES_AG_TYPE_TIME:
                    if (double.TryParse(text, NumberStyles.Float, inv, out double t))
                        return unchecked((ulong)BitConverter.DoubleToInt64Bits(t));
                    break;
                case AgesAudiographH.AGES_AG_TYPE_ENUM:
                    if (int.TryParse(text, NumberStyles.Integer, inv, out int e)) return unchecked((uint)e);
                    foreach (var entry in _catalog.Enum(enumId))
                        if (entry.name == text || entry.displayName == text) return unchecked((uint)entry.value);
                    break;
                case AgesAudiographH.AGES_AG_TYPE_BUFFER:
                    return Buffer(text, buffer, subject);
            }
            _result.Error(subject, $"'{text}' is not a {TypeName(type)}");
            return 0;
        }

        // A buffer is an asset, "asset:<guid>", a raw id (buffers made in code) or nothing.
        ulong Buffer(string text, AgesAudioBuffer buffer, string subject)
        {
            if (buffer == null && text.StartsWith("asset:", StringComparison.Ordinal))
            {
                string path = AssetDatabase.GUIDToAssetPath(text.Substring(6));
                buffer = AssetDatabase.LoadAssetAtPath<AgesAudioBuffer>(path);
                if (buffer == null) _result.Error(subject, $"the audio buffer '{text}' is missing");
            }
            if (buffer != null)
            {
                if (!_buffers.Contains(buffer)) _buffers.Add(buffer);
                // From the GUID where there is one: reading Id may write to the buffer asset, which an import must not.
                string guid = AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(buffer));
                return string.IsNullOrEmpty(guid) ? buffer.Id : AgesAudioBuffer.IdForGuid(guid);
            }
            if (text.Length == 0 || text.StartsWith("asset:", StringComparison.Ordinal)) return 0;
            if (ulong.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out ulong id)) return id;
            _result.Error(subject, $"'{text}' is not an audio buffer");
            return 0;
        }

        /// <summary>
        /// Let the library check a compiled blob the way the player will: register
        /// it under a throwaway id, then drop it. Library messages go to the console.
        /// </summary>
        public static unsafe bool DryRun(byte[] blob, out string error)
        {
            var handle = AudioGraphSystem.Open();
            ulong id = AgesAudioGraph.StableId("compile:" + Guid.NewGuid().ToString("N"));
            int code;
            fixed (byte* p = blob)
            {
                var view = new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 };
                code = handle.Api.graph_register(handle.Context, id, view, 0);
            }
            if (code < 0)
            {
                error = $"the audio library rejected the graph ({AgesCore.ResultName(code)})";
                return false;
            }
            handle.Api.graph_unregister(handle.Context, id);
            ulong freed;
            handle.Api.collect(handle.Context, &freed);
            error = null;
            return true;
        }
    }
}
