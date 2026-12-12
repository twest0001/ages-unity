// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.GraphToolkit.Editor;
using UnityEngine;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>
    /// A node of one catalogue op: ports, types, defaults and tooltips come from
    /// the loaded library. One generated subclass per op puts it in the Add menu.
    /// </summary>
    [Serializable]
    internal abstract class OpNode : Node
    {
        public const string VariableOption = "variable";
        public const string AdvancedOption = "advanced";
        public const string InputPrefix = "i:";
        public const string OutputPrefix = "o:";

        public abstract string OpName { get; }

        public bool IsVariableOp => OpName.StartsWith("ages.var.", StringComparison.Ordinal);

        OpEntry Entry
        {
            get
            {
                try { return OpCatalog.Current.Find(OpName); }
                catch (Exception e)
                {
                    Debug.LogWarning($"AGES audio graph: no catalogue for {OpName}: {e.Message}");
                    return null;
                }
            }
        }

        protected override void OnDefineOptions(IOptionDefinitionContext context)
        {
            if (IsVariableOp)
                context.AddOption<string>(VariableOption).WithDisplayName("Variable")
                    .WithTooltip("The name of a Local variable on the blackboard").Delayed().Build();
            var op = Entry;
            if (op != null && op.inputs.Exists(v => v.IsAdvanced))
                context.AddOption<bool>(AdvancedOption).WithDisplayName("Advanced inputs").Build();
        }

        protected override void OnDefinePorts(IPortDefinitionContext context)
        {
            var op = Entry;
            if (op == null) return;
            var advanced = GetNodeOptionByName(AdvancedOption);
            bool showAdvanced = advanced != null && advanced.TryGetValue(out bool show) && show;

            foreach (var vertex in op.inputs)
            {
                if (vertex.IsAdvanced && !showAdvanced) continue;
                var port = context.AddInputPort(InputPrefix + vertex.name)
                    .WithDisplayName(vertex.displayName).WithTooltip(vertex.description);
                var typed = port.WithDataType(DataTypes.PortType(vertex.type, vertex.enumId));
                object fallback = DataTypes.DefaultValue(vertex);
                if (fallback != null) typed.WithDefaultValue(fallback).Build();
                else typed.Build();
            }
            foreach (var vertex in op.outputs)
                context.AddOutputPort(OutputPrefix + vertex.name)
                    .WithDisplayName(vertex.displayName).WithTooltip(vertex.description)
                    .WithDataType(DataTypes.PortType(vertex.type, vertex.enumId)).Build();
        }
    }

    /// <summary>The graph's sound: one port per channel of the chosen layout.</summary>
    [Serializable]
    [Node("Graph", "", "Audio Output")]
    internal sealed class AudioOutputNode : Node
    {
        public enum Channels { Mono, Stereo, Quad, Surround51, Surround71 }

        const string LayoutOption = "layout";

        static readonly string[][] Names =
        {
            new[] { "Mono" },
            new[] { "Left", "Right" },
            new[] { "Front Left", "Front Right", "Back Left", "Back Right" },
            new[] { "Front Left", "Front Right", "Center", "Low Frequency", "Side Left", "Side Right" },
            new[]
            {
                "Front Left", "Front Right", "Center", "Low Frequency", "Back Left", "Back Right", "Side Left",
                "Side Right",
            },
        };

        public static string ChannelPort(int channel) => "channel" + channel;

        public string[] ChannelNames
        {
            get
            {
                var option = GetNodeOptionByName(LayoutOption);
                var layout = option != null && option.TryGetValue(out Channels value) ? value : Channels.Stereo;
                return Names[(int)layout];
            }
        }

        protected override void OnDefineOptions(IOptionDefinitionContext context) =>
            context.AddOption<Channels>(LayoutOption).WithDisplayName("Layout").WithDefaultValue(Channels.Stereo)
                .Build();

        protected override void OnDefinePorts(IPortDefinitionContext context)
        {
            var names = ChannelNames;
            for (int i = 0; i < names.Length; i++)
                context.AddInputPort<AudioSignal>(ChannelPort(i)).WithDisplayName(names[i]).Build();
        }
    }

    /// <summary>Fires when the voice starts playing.</summary>
    [Serializable]
    [Node("Graph", "", "On Play")]
    internal sealed class OnPlayNode : Node
    {
        public const string Port = "play";

        protected override void OnDefinePorts(IPortDefinitionContext context) =>
            context.AddOutputPort<TriggerSignal>(Port).WithDisplayName("Play").Build();
    }

    /// <summary>A trigger here ends the voice (the graph is a one-shot).</summary>
    [Serializable]
    [Node("Graph", "", "On Finished")]
    internal sealed class OnFinishedNode : Node
    {
        public const string Port = "finished";

        protected override void OnDefinePorts(IPortDefinitionContext context) =>
            context.AddInputPort<TriggerSignal>(Port).WithDisplayName("Finished").Build();
    }

    /// <summary>Where the listener hears this voice from, set by the game each frame.</summary>
    [Serializable]
    [Node("Graph", "", "Listener Relative")]
    internal sealed class ListenerNode : Node
    {
        public const string Azimuth = "Azimuth";
        public const string Elevation = "Elevation";
        public const string Distance = "Distance";

        protected override void OnDefinePorts(IPortDefinitionContext context)
        {
            context.AddOutputPort<float>(Azimuth).WithTooltip("Degrees: 0 right, 90 front").Build();
            context.AddOutputPort<float>(Elevation).WithTooltip("Degrees: +90 straight up").Build();
            context.AddOutputPort<float>(Distance).WithTooltip("Metres").Build();
        }
    }
}
