// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using Unity.GraphToolkit.Editor;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>The authored graph as a GraphDocument, with subgraphs flattened into it.</summary>
    internal static class GraphConverter
    {
        /// <summary>A node's uid from its document id; stable across edits of other nodes, so live update and probes follow it.</summary>
        internal static long Uid(string id)
        {
            long uid = unchecked((long)AgesAudioGraph.StableId(id));
            return uid == 0 ? 1 : uid;
        }

        public sealed class Result
        {
            public readonly GraphDocument document = new GraphDocument();
            public readonly List<GraphDiagnostic> diagnostics = new List<GraphDiagnostic>();
            /// <summary>Asset paths of the subgraphs used (for import dependencies).</summary>
            public readonly HashSet<string> subgraphs = new HashSet<string>();
            internal readonly Dictionary<string, INode> nodes = new Dictionary<string, INode>();

            public bool TryGetNode(string subject, out INode node)
            {
                if (nodes.TryGetValue(subject, out node)) return true;
                int dot = subject.LastIndexOf('.'); // "node.Input" subjects
                return dot > 0 && nodes.TryGetValue(subject.Substring(0, dot), out node);
            }
        }

        /// <summary>Where one input's value comes from.</summary>
        struct Source
        {
            public string from, input, value;
            public AgesAudioBuffer buffer;
            public bool Empty => from == null && input == null && value == null && buffer == null;
        }

        /// <summary>One graph being flattened: the top graph, or one use of a subgraph.</summary>
        sealed class Scope
        {
            public Graph graph;
            public string prefix = "";
            public int depth;
            public ISubgraphNode call; // null for the top graph
            public Scope parent;
            public INode shownAs;      // the top-level node diagnostics are drawn on
            public readonly Dictionary<IVariable, string> getters = new Dictionary<IVariable, string>();
        }

        const int MaxDepth = 16;

        public static Result Convert(Graph graph, OpCatalog catalog)
        {
            var result = new Result();
            new Walker(result, catalog).Top(graph);
            return result;
        }

        sealed class Walker
        {
            readonly Result _result;
            readonly GraphDocument _doc;
            readonly OpCatalog _catalog;
            readonly Dictionary<string, DocInput> _inputs = new Dictionary<string, DocInput>();
            readonly Dictionary<(string prefix, INode node), Scope> _calls = new Dictionary<(string, INode), Scope>();

            public Walker(Result result, OpCatalog catalog)
            {
                _result = result;
                _doc = result.document;
                _catalog = catalog;
            }

            void Error(string subject, string message) =>
                _result.diagnostics.Add(new GraphDiagnostic(DiagnosticSeverity.Error, subject, message));

            public void Top(Graph graph)
            {
                var scope = new Scope { graph = graph };
                foreach (var variable in graph.GetVariables())
                    if (variable.VariableKind == VariableKind.Input) AddParameter(variable);
                Walk(scope);
                Outputs(scope);
                MarkConstructorInputs();
            }

            void AddParameter(IVariable variable)
            {
                int type = DataTypes.LibraryType(variable.DataType, out _);
                var input = new DocInput { name = variable.Name, type = GraphCompiler.TypeName(type) };
                if (DataTypes.Format(VariableDefault(variable), out var text, out var buffer))
                {
                    input.value = text;
                    input.buffer = buffer;
                }
                Add(input);
            }

            void Add(DocInput input)
            {
                if (_inputs.ContainsKey(input.name))
                {
                    Error(input.name, $"'{input.name}' is both a parameter and a built-in input; rename the parameter");
                    return;
                }
                _inputs.Add(input.name, input);
                _doc.inputs.Add(input);
            }

            // Built-in inputs appear once, however many nodes read them.
            string BuiltIn(string name, string type, string role)
            {
                if (!_inputs.TryGetValue(name, out var input)) Add(new DocInput { name = name, type = type, role = role });
                else if (input.role != role)
                    Error(name, $"'{name}' is both a parameter and a built-in input; rename the parameter");
                return name;
            }

            void Walk(Scope scope)
            {
                foreach (var variable in scope.graph.GetVariables())
                {
                    if (variable.VariableKind != VariableKind.Local) continue;
                    int type = DataTypes.LibraryType(variable.DataType, out _);
                    var declared = new DocVariable
                        { name = scope.prefix + variable.Name, type = GraphCompiler.TypeName(type) };
                    if (DataTypes.Format(VariableDefault(variable), out var text, out _)) declared.value = text;
                    _doc.variables.Add(declared);
                }

                foreach (var node in scope.graph.GetNodes())
                {
                    switch (node)
                    {
                        case OpNode op:
                            AddOp(scope, op);
                            break;
                        case IVariableNode write when write.Variable.VariableKind == VariableKind.Local &&
                                                      write.Mode == VariableNodeMode.Set:
                            AddWrite(scope, write);
                            break;
                        case ISubgraphNode call:
                            Call(scope, call);
                            break;
                    }
                }
            }

            static string Id(Scope scope, INode node) => scope.prefix + node.ID;

            // Stable across edits of other nodes, so live update and probes follow a node.

            DocNode NewNode(Scope scope, string id, string opName, string name, INode shownAs)
            {
                var node = new DocNode { id = id, uid = Uid(id), op = opName, name = name };
                _doc.nodes.Add(node);
                _result.nodes[id] = scope.shownAs ?? shownAs;
                return node;
            }

            void AddOp(Scope scope, OpNode node)
            {
                var entry = _catalog.Find(node.OpName);
                var doc = NewNode(scope, Id(scope, node), node.OpName, entry?.displayName ?? node.OpName, node);
                if (node.IsVariableOp)
                {
                    var option = node.GetNodeOptionByName(OpNode.VariableOption);
                    string variable = option != null && option.TryGetValue(out string text) ? text : "";
                    doc.variable = scope.prefix + variable;
                }
                if (entry == null) return; // the compiler reports the unknown op
                foreach (var vertex in entry.inputs)
                {
                    var port = node.GetInputPortByName(OpNode.InputPrefix + vertex.name);
                    if (port == null) continue; // hidden advanced input: the default
                    var source = Read(scope, port);
                    if (source.Empty || (!port.IsConnected && IsDefault(vertex, source.value))) continue;
                    doc.pins.Add(new DocPin
                    {
                        name = vertex.name, from = source.from, input = source.input, value = source.value,
                        buffer = source.buffer,
                    });
                }
            }

            static bool IsDefault(OpVertexEntry vertex, string value) =>
                DataTypes.Format(DataTypes.DefaultValue(vertex), out var text, out _) && text == value;

            void AddWrite(Scope scope, IVariableNode node)
            {
                var port = node.GetInputPorts().FirstOrDefault();
                if (port == null || !port.IsConnected) return;
                var variable = node.Variable;
                string id = Id(scope, node);
                var doc = NewNode(scope, id, VariableOpName("set", variable), "Set " + variable.Name, node);
                doc.variable = scope.prefix + variable.Name;
                var source = Read(scope, port);
                doc.pins.Add(new DocPin
                    { name = "Value", from = source.from, input = source.input, value = source.value });
            }

            static string VariableOpName(string verb, IVariable variable)
            {
                int type = DataTypes.LibraryType(variable.DataType, out _);
                string suffix = GraphCompiler.TypeName(type).ToLowerInvariant().Replace("[]", "_array");
                return $"ages.var.{verb}.{suffix}";
            }

            // The value an input port receives.
            Source Read(Scope scope, IPort port)
            {
                if (!port.IsConnected) return Value(PortValue(port));

                var output = port.FirstConnectedPort;
                var node = output.GetNode();
                switch (node)
                {
                    case OpNode _:
                        return new Source { from = Id(scope, node) + "." + output.Name.Substring(OpNode.OutputPrefix.Length) };
                    case OnPlayNode _:
                        return new Source { input = BuiltIn("Play", "Trigger", "Play") };
                    case ListenerNode _:
                        return new Source { input = BuiltIn(output.Name, "Float", output.Name) };
                    case IConstantNode constant:
                        return Value(ConstantValue(constant));
                    case IVariableNode variable:
                        return ReadVariable(scope, variable);
                    case ISubgraphNode call:
                        return ReadSubgraphOutput(scope, call, output);
                    default:
                        Error(Id(scope, port.GetNode()), $"'{port.DisplayName}' is connected to an unsupported node");
                        return default;
                }
            }

            static Source Value(object value)
            {
                if (!DataTypes.Format(value, out var text, out var buffer)) return default;
                return new Source { value = text, buffer = buffer };
            }

            Source ReadVariable(Scope scope, IVariableNode node)
            {
                var variable = node.Variable;
                if (variable.VariableKind == VariableKind.Input)
                {
                    if (scope.call == null) return new Source { input = variable.Name };
                    // Inside a subgraph: whatever the calling node receives on that port.
                    var port = SubgraphPort(scope.call.GetInputPorts(), variable.Name);
                    if (port == null) return Value(VariableDefault(variable));
                    var source = Read(scope.parent, port);
                    return source.Empty ? Value(VariableDefault(variable)) : source;
                }
                if (variable.VariableKind == VariableKind.Output)
                {
                    Error(Id(scope, node), $"output '{variable.Name}' cannot be read; use a Local variable");
                    return default;
                }
                if (!scope.getters.TryGetValue(variable, out string id))
                {
                    id = scope.prefix + "get:" + variable.ID;
                    scope.getters.Add(variable, id);
                    NewNode(scope, id, VariableOpName("get", variable), "Get " + variable.Name, node)
                        .variable = scope.prefix + variable.Name;
                }
                return new Source { from = id + ".Value" };
            }

            // GTK names a subgraph node's ports after the subgraph's variables.
            static IPort SubgraphPort(IEnumerable<IPort> ports, string variable) =>
                ports.FirstOrDefault(p => p.DisplayName == variable) ?? ports.FirstOrDefault(p => p.Name == variable);

            Scope Call(Scope scope, ISubgraphNode call)
            {
                var key = (scope.prefix, (INode)call);
                if (_calls.TryGetValue(key, out var inner)) return inner;

                var graph = call.GetSubgraph();
                string id = Id(scope, call);
                _result.nodes[id] = scope.shownAs ?? call;
                if (graph == null || scope.depth >= MaxDepth)
                {
                    Error(id, graph == null ? "the subgraph is missing" : "subgraphs are nested too deeply (a cycle?)");
                    _calls.Add(key, null);
                    return null;
                }
                string path = GraphDatabase.GetGraphAssetPath(graph);
                if (!string.IsNullOrEmpty(path)) _result.subgraphs.Add(path);

                inner = new Scope
                {
                    graph = graph, prefix = id + "/", depth = scope.depth + 1, call = call, parent = scope,
                    shownAs = scope.shownAs ?? call,
                };
                _calls.Add(key, inner);
                Walk(inner);
                return inner;
            }

            Source ReadSubgraphOutput(Scope scope, ISubgraphNode call, IPort output)
            {
                var inner = Call(scope, call);
                if (inner == null) return default;
                var variable = inner.graph.GetVariables().FirstOrDefault(v =>
                    v.VariableKind == VariableKind.Output && (v.Name == output.DisplayName || v.Name == output.Name));
                var port = variable == null ? null : WrittenPort(inner.graph, variable);
                if (port == null)
                {
                    Error(Id(scope, call), $"the subgraph does not set its output '{output.DisplayName}'");
                    return default;
                }
                return Read(inner, port);
            }

            static IPort WrittenPort(Graph graph, IVariable variable) =>
                graph.GetNodes().OfType<IVariableNode>()
                    .Where(n => n.Variable == variable)
                    .SelectMany(n => n.GetInputPorts())
                    .FirstOrDefault(p => p.IsConnected);

            // The graph's results: Output variables, the audio output node and On Finished.
            void Outputs(Scope scope)
            {
                AudioOutputNode audio = null;
                foreach (var node in scope.graph.GetNodes())
                {
                    if (node is AudioOutputNode out_)
                    {
                        if (audio != null) Error(Id(scope, node), "a graph has one Audio Output node");
                        else Channels(scope, audio = out_);
                    }
                    else if (node is OnFinishedNode finished)
                    {
                        var port = finished.GetInputPortByName(OnFinishedNode.Port);
                        if (port.IsConnected) AddOutput(scope, "Finished", "Trigger", "Finished", false, port, finished);
                    }
                }

                foreach (var variable in scope.graph.GetVariables())
                {
                    if (variable.VariableKind != VariableKind.Output) continue;
                    int type = DataTypes.LibraryType(variable.DataType, out _);
                    var port = WrittenPort(scope.graph, variable);
                    bool watch = type != AgesAudiographH.AGES_AG_TYPE_AUDIO &&
                                 type != AgesAudiographH.AGES_AG_TYPE_TRIGGER &&
                                 (type & AgesAudiographH.AGES_AG_TYPE_ARRAY) == 0;
                    if (port != null)
                        AddOutput(scope, variable.Name, GraphCompiler.TypeName(type), null, watch, port, null);
                    else
                        _doc.outputs.Add(new DocOutput
                            { name = variable.Name, type = GraphCompiler.TypeName(type), watch = watch });
                }
            }

            void Channels(Scope scope, AudioOutputNode node)
            {
                var names = node.ChannelNames;
                _result.nodes[Id(scope, node)] = node;
                for (int i = 0; i < names.Length; i++)
                {
                    _result.nodes[names[i]] = node;
                    var port = node.GetInputPortByName(AudioOutputNode.ChannelPort(i));
                    if (port == null || !port.IsConnected)
                        Error(Id(scope, node), $"connect the '{names[i]}' channel");
                    else AddOutput(scope, names[i], "Audio", "Channel" + i, false, port, node);
                }
            }

            void AddOutput(Scope scope, string name, string type, string role, bool watch, IPort port, INode shownAs)
            {
                var source = Read(scope, port);
                if (shownAs != null) _result.nodes[name] = shownAs;
                _doc.outputs.Add(new DocOutput
                {
                    name = name, type = type, role = role, watch = watch, from = source.from, input = source.input,
                    value = source.value,
                });
            }

            // A parameter wired to a construction-time input must itself be one.
            void MarkConstructorInputs()
            {
                foreach (var node in _doc.nodes)
                {
                    var entry = _catalog.Find(node.op);
                    if (entry == null) continue;
                    foreach (var pin in node.pins)
                    {
                        int vertex = pin.input == null ? -1 : entry.Input(pin.name);
                        if (vertex >= 0 &&
                            (entry.inputs[vertex].flags & AgesAudiographH.AGES_AG_VERTEX_CONSTRUCTOR) != 0 &&
                            _inputs.TryGetValue(pin.input, out var input))
                            input.constructor = true;
                    }
                }
            }
        }

        // GTK's typed getters are generic only; port, constant and variable types are known at run time.
        static object PortValue(IPort port) => Get(nameof(PortValueOf), port.DataType, port);
        static object ConstantValue(IConstantNode node) => Get(nameof(ConstantValueOf), node.DataType, node);
        static object VariableDefault(IVariable variable) => Get(nameof(VariableDefaultOf), variable.DataType, variable);

        static object Get(string method, Type type, object target)
        {
            if (type == null || type == typeof(AudioSignal) || type == typeof(TriggerSignal)) return null;
            return typeof(GraphConverter).GetMethod(method, BindingFlags.NonPublic | BindingFlags.Static)
                .MakeGenericMethod(type).Invoke(null, new[] { target });
        }

        static object PortValueOf<T>(IPort port) => port.TryGetValue(out T value) ? value : (object)null;
        static object ConstantValueOf<T>(IConstantNode node) => node.TryGetValue(out T value) ? value : (object)null;
        static object VariableDefaultOf<T>(IVariable variable) =>
            variable.TryGetDefaultValue(out T value) ? value : (object)null;
    }
}
