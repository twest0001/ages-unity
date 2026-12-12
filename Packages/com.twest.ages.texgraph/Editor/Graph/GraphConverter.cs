// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using Unity.GraphToolkit.Editor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Texgraph.Editor
{
    /// <summary>A problem found while converting or diagnosing; `node` is the node to mark.</summary>
    internal readonly struct ConvertDiagnostic
    {
        public readonly INode node;
        public readonly bool error;
        public readonly string message;
        public ConvertDiagnostic(INode node, bool error, string message) { this.node = node; this.error = error; this.message = message; }
        public override string ToString() => message;
    }

    /// <summary>The result of converting an authored graph. Dispose it when the asset is not kept.</summary>
    internal sealed class ConvertResult : IDisposable
    {
        public TextureGraphAsset asset;
        public readonly List<ConvertDiagnostic> diagnostics = new List<ConvertDiagnostic>();
        public readonly Dictionary<int, INode> nodes = new Dictionary<int, INode>();

        public bool HasErrors => diagnostics.Any(d => d.error);

        /// <summary>Converter problems, then the library's diagnostics of the compiled graph.</summary>
        public List<ConvertDiagnostic> Diagnose()
        {
            var all = new List<ConvertDiagnostic>(diagnostics);
            if (asset == null) return all;
            foreach (var (uid, message) in TextureGraphValidateAll.DiagnoseEntries(asset))
            {
                nodes.TryGetValue((int)uid, out var node);
                all.Add(new ConvertDiagnostic(node, true, message));
            }
            return all;
        }

        public void Dispose()
        {
            if (asset != null) Object.DestroyImmediate(asset);
            asset = null;
        }
    }

    /// <summary>Turns the authored .agtg graph into a TextureGraphAsset.</summary>
    internal static class GraphConverter
    {
        /// <summary>A node's id: stable across edits of other nodes, nonzero.</summary>
        internal static int StableId(string text)
        {
            uint hash = 2166136261u;
            foreach (char c in text ?? "") hash = unchecked((hash ^ c) * 16777619u);
            int id = (int)(hash & 0x7FFFFFFF);
            return id == 0 ? 1 : id;
        }

        public static ConvertResult Convert(Graph graph)
        {
            var result = new ConvertResult { asset = ScriptableObject.CreateInstance<TextureGraphAsset>() };
            new Walker(result, OpCatalog.Current).Run(graph);
            return result;
        }

        sealed class Walker
        {
            readonly ConvertResult _result;
            readonly TextureGraphAsset _asset;
            readonly Dictionary<string, TextureGraphOp> _ops;
            readonly Dictionary<INode, int> _ids = new Dictionary<INode, int>();
            readonly Dictionary<string, TextureGraphParameter> _parameters = new Dictionary<string, TextureGraphParameter>();

            public Walker(ConvertResult result, Dictionary<string, TextureGraphOp> ops)
            {
                _result = result;
                _asset = result.asset;
                _ops = ops;
            }

            void Report(INode node, bool error, string message) =>
                _result.diagnostics.Add(new ConvertDiagnostic(node, error, message));

            public void Run(Graph graph)
            {
                foreach (var variable in graph.GetVariables())
                    if (variable.VariableKind == VariableKind.Input) AddParameter(variable);

                var nodes = graph.GetNodes().ToList();

                // Ids first, so edges can point forward.
                var used = new HashSet<int>();
                foreach (var node in nodes.OfType<OpNode>())
                {
                    int id = StableId(node.ID.ToString());
                    while (!used.Add(id)) id = id == int.MaxValue ? 1 : id + 1;
                    _ids[node] = id;
                    _result.nodes[id] = node;
                }

                GraphSettingsNode settings = null;
                foreach (var node in nodes)
                    if (node is GraphSettingsNode s)
                    {
                        if (settings != null) Report(node, true, "A graph has one Graph Settings node.");
                        else settings = s;
                    }
                if (settings != null)
                {
                    _asset.log2Width = Mathf.Clamp(settings.Width, 2, 13);
                    _asset.log2Height = Mathf.Clamp(settings.Height, 2, 13);
                    _asset.defaultFormat = (int)settings.Format;
                }

                foreach (var node in nodes.OfType<OpNode>()) AddOp(node);

                var names = new HashSet<string>();
                foreach (var node in nodes.OfType<TextureOutputNode>()) AddOutput(node, names);
                if (_asset.outputs.Count == 0)
                    Report(null, false, "The graph has no connected Texture Output node, so it makes no textures.");
            }

            void AddParameter(IVariable variable)
            {
                int type = DataTypes.LibraryType(variable.DataType, out _);
                if (type == 0 || type == AgesTexgraphH.AGES_TG_TYPE_IMAGE_REF) return;
                DataTypes.ToVector(VariableDefault(variable), out var value);
                _asset.parameters.Add(new TextureGraphParameter { name = variable.Name, type = type, value = value });
                _parameters[variable.Name] = _asset.parameters[_asset.parameters.Count - 1];
            }

            void AddOp(OpNode node)
            {
                if (!_ops.TryGetValue(node.OpName, out var op))
                {
                    Report(node, true, $"The library has no node type {node.OpName}.");
                    return;
                }
                var doc = new TextureGraphNode
                {
                    id = _ids[node], op = node.OpName,
                    sizeMode = (int)node.Option(OpNode.SizeOption, NodeSize.GraphDefault),
                    log2Width = node.Option(OpNode.WidthOption, 10), log2Height = node.Option(OpNode.HeightOption, 10),
                    format = (int)node.Option(OpNode.FormatOption, NodeFormat.Auto),
                    seed = unchecked((uint)node.Option(OpNode.SeedOption, 0)),
                };
                foreach (var pin in op.Pins)
                {
                    if (DataTypes.IsTextOption(pin))
                    {
                        var text = ReadText(node, pin);
                        if (text != null) doc.pins.Add(text);
                        continue;
                    }
                    var port = node.GetInputPortByName(OpNode.PinPrefix + pin.Key);
                    if (port == null) continue;
                    var setting = ReadPin(node, pin, port);
                    if (setting != null) doc.pins.Add(setting);
                }
                _asset.nodes.Add(doc);
            }

            TextureGraphPinSetting ReadText(OpNode node, TextureGraphPin pin)
            {
                string text = node.Option(OpNode.TextPrefix + pin.Key, DataTypes.DefaultText(pin));
                var setting = new TextureGraphPinSetting { key = pin.Key, bind = TextureGraphBind.Value };
                string error;
                bool ok = pin.Type == AgesTexgraphH.AGES_TG_TYPE_GRADIENT
                    ? ValueText.TryParseGradient(text, out setting.gradient, out error)
                    : ValueText.TryParseCurve(text, out setting.curve, out error);
                if (ok) return setting;
                Report(node, true, $"{pin.Display}: {error}");
                return null;
            }

            TextureGraphPinSetting ReadPin(INode owner, TextureGraphPin pin, IPort port)
            {
                if (port.IsConnected)
                {
                    var source = port.FirstConnectedPort;
                    var from = source.GetNode();
                    switch (from)
                    {
                        case OpNode op:
                            return new TextureGraphPinSetting { key = pin.Key, bind = TextureGraphBind.Node, source = _ids[op] };
                        case IVariableNode variable when variable.Variable.VariableKind == VariableKind.Input:
                            if (!_parameters.ContainsKey(variable.Variable.Name))
                            {
                                Report(owner, true, $"'{variable.Variable.Name}' cannot be a texture graph parameter.");
                                return null;
                            }
                            return new TextureGraphPinSetting
                                { key = pin.Key, bind = TextureGraphBind.Parameter, parameter = variable.Variable.Name };
                        case IConstantNode constant:
                            return Value(pin, ConstantValue(constant));
                        default:
                            Report(owner, true, $"'{port.DisplayName}' is connected to a node that cannot feed it.");
                            return null;
                    }
                }
                if (pin.Type == AgesTexgraphH.AGES_TG_TYPE_IMAGE) return null; // the library default
                return Value(pin, PortValue(port));
            }

            static TextureGraphPinSetting Value(TextureGraphPin pin, object value)
            {
                var setting = new TextureGraphPinSetting { key = pin.Key, bind = TextureGraphBind.Value };
                switch (pin.Type)
                {
                    case AgesTexgraphH.AGES_TG_TYPE_IMAGE_REF: setting.image = value as Texture2D; return setting.image == null ? null : setting;
                    case AgesTexgraphH.AGES_TG_TYPE_HOST_REF: setting.material = value as Material; return setting.material == null ? null : setting;
                    default:
                        if (!DataTypes.ToVector(value, out setting.value)) return null;
                        // An unchanged default stays "default", so a library update that improves one is picked up.
                        return setting.value == pin.Default ? null : setting;
                }
            }

            void AddOutput(TextureOutputNode node, HashSet<string> names)
            {
                var port = node.GetInputPortByName(TextureOutputNode.InputPort);
                if (port == null || !port.IsConnected)
                {
                    Report(node, false, "Connect a texture to this output.");
                    return;
                }
                var from = port.FirstConnectedPort.GetNode();
                if (!(from is OpNode op))
                {
                    Report(node, true, "A texture output needs a node that makes an image.");
                    return;
                }
                string name = node.OutputName;
                if (!names.Add(name))
                {
                    Report(node, true, $"Two outputs are named '{name}'.");
                    return;
                }
                _asset.outputs.Add(new TextureGraphOutput { name = name, node = _ids[op], sRGB = node.Srgb, normalMap = node.NormalMap });
            }
        }

        // GTK's typed getters are generic only; port, constant and variable types are known at run time.
        static object PortValue(IPort port) => Get(nameof(PortValueOf), port.DataType, port);
        static object ConstantValue(IConstantNode node) => Get(nameof(ConstantValueOf), node.DataType, node);
        static object VariableDefault(IVariable variable) => Get(nameof(VariableDefaultOf), variable.DataType, variable);

        static object Get(string method, Type type, object target)
        {
            if (type == null || type == typeof(TgImage)) return null;
            return typeof(GraphConverter).GetMethod(method, BindingFlags.NonPublic | BindingFlags.Static)
                .MakeGenericMethod(type).Invoke(null, new[] { target });
        }

        static object PortValueOf<T>(IPort port) => port.TryGetValue(out T value) ? value : (object)null;
        static object ConstantValueOf<T>(IConstantNode node) => node.TryGetValue(out T value) ? value : (object)null;
        static object VariableDefaultOf<T>(IVariable variable) =>
            variable.TryGetDefaultValue(out T value) ? value : (object)null;
    }
}
