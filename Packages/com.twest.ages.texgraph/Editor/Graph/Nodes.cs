// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.GraphToolkit.Editor;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>How a node picks the size of its result.</summary>
    public enum NodeSize { GraphDefault = 0, FromFirstInput = 1, Absolute = 2 }

    /// <summary>Pixel format of a node's result (Auto picks from the node and the graph default).</summary>
    public enum NodeFormat { Auto = 0, R8 = 1, RG8 = 2, RGBA8 = 3, R16F = 4, RG16F = 5, RGBA16F = 6, R32F = 7, RGBA32F = 8 }

    /// <summary>
    /// A node of one catalogue op: ports, types, defaults and display names come from the loaded
    /// library. One generated subclass per op puts it in the Add menu (OpNodes.g.cs).
    /// </summary>
    [Serializable]
    internal abstract class OpNode : Node
    {
        public const string PinPrefix = "p:";
        public const string OutputPort = "out";
        public const string SizeOption = "size";
        public const string WidthOption = "log2Width";
        public const string HeightOption = "log2Height";
        public const string FormatOption = "format";
        public const string SeedOption = "seed";
        public const string TextPrefix = "o:";

        public abstract string OpName { get; }

        TextureGraphOp Entry
        {
            get
            {
                try { return OpCatalog.Current.TryGetValue(OpName, out var op) ? op : null; }
                catch (Exception e)
                {
                    Debug.LogWarning($"AGES texture graph: no catalog for {OpName}: {e.Message}");
                    return null;
                }
            }
        }

        protected override void OnDefineOptions(IOptionDefinitionContext context)
        {
            context.AddOption<NodeSize>(SizeOption).WithDisplayName("Size")
                .WithTooltip("Use the graph size, the size of the first connected image, or an absolute size.")
                .WithDefaultValue(NodeSize.GraphDefault).Build();
            context.AddOption<int>(WidthOption).WithDisplayName("Width (log2)")
                .WithTooltip("Absolute width as a power of two: 10 is 1024. With the size set to the first input, a bias added to its size.")
                .WithDefaultValue(10).Build();
            context.AddOption<int>(HeightOption).WithDisplayName("Height (log2)")
                .WithTooltip("Absolute height as a power of two: 10 is 1024. With the size set to the first input, a bias added to its size.")
                .WithDefaultValue(10).Build();
            context.AddOption<NodeFormat>(FormatOption).WithDisplayName("Format")
                .WithTooltip("Pixel format of the result. Auto uses the graph default and the channels the node needs.")
                .WithDefaultValue(NodeFormat.Auto).Build();
            context.AddOption<int>(SeedOption).WithDisplayName("Seed")
                .WithTooltip("Random seed; the same seed gives the same result.").WithDefaultValue(0).Build();
            var op = Entry;
            if (op == null) return;
            foreach (var pin in op.Pins)
                if (DataTypes.IsTextOption(pin))
                    context.AddOption<string>(TextPrefix + pin.Key).WithDisplayName(pin.Display)
                        .WithTooltip(pin.Type == AgesTexgraphH.AGES_TG_TYPE_GRADIENT
                            ? "Gradient stops, position:#RRGGBB separated by spaces, for example 0:#000000 1:#FFFFFF."
                            : "Curve keys, time,value separated by spaces, for example 0,0 1,1.")
                        .WithDefaultValue(DataTypes.DefaultText(pin)).Delayed().Build();
        }

        protected override void OnDefinePorts(IPortDefinitionContext context)
        {
            var op = Entry;
            if (op == null) return;
            foreach (var pin in op.Pins)
            {
                if (DataTypes.IsTextOption(pin)) continue;
                var port = context.AddInputPort(PinPrefix + pin.Key).WithDisplayName(pin.Display)
                    .WithDataType(DataTypes.PortType(pin));
                object fallback = DataTypes.DefaultValue(pin);
                if (fallback != null) port.WithDefaultValue(fallback).Build();
                else port.Build();
            }
            context.AddOutputPort(OutputPort).WithDisplayName("Result").WithDataType(typeof(TgImage)).Build();
        }

        public T Option<T>(string name, T fallback)
        {
            var option = GetNodeOptionByName(name);
            return option != null && option.TryGetValue(out T value) ? value : fallback;
        }
    }

    /// <summary>A named texture the graph makes. Components and bakes find it by this name.</summary>
    [Serializable]
    [Node("Graph", "", "Texture Output")]
    internal sealed class TextureOutputNode : Node
    {
        public const string InputPort = "in";
        public const string NameOption = "name";
        public const string SrgbOption = "srgb";
        public const string NormalOption = "normalMap";

        protected override void OnDefineOptions(IOptionDefinitionContext context)
        {
            context.AddOption<string>(NameOption).WithDisplayName("Name")
                .WithTooltip("Name of the output, used to find it from a component or code.")
                .WithDefaultValue("BaseColor").Delayed().Build();
            context.AddOption<bool>(SrgbOption).WithDisplayName("sRGB")
                .WithTooltip("The texture holds colors, so it is saved with sRGB encoding. Clear it for data such as height or roughness.")
                .WithDefaultValue(true).Build();
            context.AddOption<bool>(NormalOption).WithDisplayName("Normal map")
                .WithTooltip("The texture is a tangent-space normal map.").WithDefaultValue(false).Build();
        }

        protected override void OnDefinePorts(IPortDefinitionContext context) =>
            context.AddInputPort<TgImage>(InputPort).WithDisplayName("Texture").Build();

        public string OutputName
        {
            get
            {
                var option = GetNodeOptionByName(NameOption);
                return option != null && option.TryGetValue(out string value) && !string.IsNullOrWhiteSpace(value)
                    ? value : "Output";
            }
        }

        public bool Srgb => GetNodeOptionByName(SrgbOption) is { } o && o.TryGetValue(out bool v) ? v : true;
        public bool NormalMap => GetNodeOptionByName(NormalOption) is { } o && o.TryGetValue(out bool v) && v;
    }

    /// <summary>Default size and pixel format of the graph. Optional: without it the graph is 1024 by 1024.</summary>
    [Serializable]
    [Node("Graph", "", "Graph Settings")]
    internal sealed class GraphSettingsNode : Node
    {
        public const string WidthOption = "log2Width";
        public const string HeightOption = "log2Height";
        public const string FormatOption = "format";

        protected override void OnDefineOptions(IOptionDefinitionContext context)
        {
            context.AddOption<int>(WidthOption).WithDisplayName("Width (log2)")
                .WithTooltip("Default width as a power of two, 2 to 13: 10 is 1024.").WithDefaultValue(10).Build();
            context.AddOption<int>(HeightOption).WithDisplayName("Height (log2)")
                .WithTooltip("Default height as a power of two, 2 to 13: 10 is 1024.").WithDefaultValue(10).Build();
            context.AddOption<NodeFormat>(FormatOption).WithDisplayName("Default format")
                .WithTooltip("Pixel format of nodes set to Auto.").WithDefaultValue(NodeFormat.Auto).Build();
        }

        public int Width => GetNodeOptionByName(WidthOption) is { } o && o.TryGetValue(out int v) ? v : 10;
        public int Height => GetNodeOptionByName(HeightOption) is { } o && o.TryGetValue(out int v) ? v : 10;
        public NodeFormat Format =>
            GetNodeOptionByName(FormatOption) is { } o && o.TryGetValue(out NodeFormat v) ? v : NodeFormat.Auto;
    }
}
