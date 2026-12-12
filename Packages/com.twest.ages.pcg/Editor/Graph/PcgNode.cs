// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections.LowLevel.Unsafe;
using Unity.GraphToolkit.Editor;

namespace Ages.Pcg.Editor
{
    /// <summary>A settings field a graph parameter (or a GetParam node) can override per run.</summary>
    internal readonly struct OverrideField
    {
        public readonly string Field;
        public readonly string Label;
        public readonly uint Offset;

        OverrideField(string field, string label, uint offset)
        {
            Field = field;
            Label = label;
            Offset = offset;
        }

        public static OverrideField Of<T>(string field, string label) where T : struct =>
            new OverrideField(field, label, (uint)UnsafeUtility.GetFieldOffset(typeof(T).GetField(field)));
    }

    /// <summary>
    /// Base of every node of a procedural graph. The generated subclasses declare one
    /// option per settings field and write the settings struct; the pins come from the
    /// runtime's <see cref="NodeCatalog"/>, which the blob builder uses too.
    /// </summary>
    [Serializable]
    internal abstract class PcgNode : Node
    {
        public const string SeedOption = "seed";
        public const string DisabledOption = "disabled";
        public const string DebugOption = "debug_draw";
        public const string ShowOverridesOption = "show_override_pins";
        public const string OverridePrefix = "ovr_";

        /// <summary>AGES_PCG_NODE_*.</summary>
        public abstract int Kind { get; }
        public abstract string KindTitle { get; }
        public virtual bool UsesSeed => false;
        public virtual IReadOnlyList<OverrideField> Overrides => Array.Empty<OverrideField>();

        protected override void OnDefineOptions(IOptionDefinitionContext context)
        {
            DefineSettings(context);
            if (UsesSeed)
                Option(context, SeedOption, "Seed", GraphBlobBuilder.DefaultSeed(Kind), false,
                       "Combined with the generator's seed.");
            Option(context, DisabledOption, "Disabled", false, false, "Pass the first input through.");
            Option(context, DebugOption, "Debug draw", false, false, "Show this node's points in the Scene view.");
            if (Overrides.Count > 0)
                Option(context, ShowOverridesOption, "Override pins", false, false,
                       "Show an input pin for each setting, to drive it from a graph parameter.");
        }

        /// <summary>One option per settings field (generated).</summary>
        protected virtual void DefineSettings(IOptionDefinitionContext context) { }

        protected override void OnDefinePorts(IPortDefinitionContext context)
        {
            DefinePins(context);
            if (Overrides.Count == 0 || !Get<bool>(ShowOverridesOption)) return;
            foreach (var o in Overrides)
                PortTypes.AddInput(context, OverridePrefix + o.Field, AgesPcgH.AGES_PCG_DATA_PARAM, o.Label, single: true);
        }

        /// <summary>The data pins: the runtime catalog's pins of this kind.</summary>
        protected virtual void DefinePins(IPortDefinitionContext context)
        {
            var info = NodeCatalog.Find(Kind);
            if (info == null) return;
            foreach (var pin in info.Pins)
            {
                if (pin.Output) PortTypes.AddOutput(context, pin.Label, pin.DataMask);
                else PortTypes.AddInput(context, pin.Label, pin.DataMask,
                                        single: (pin.Flags & AgesPcgGraphH.AGES_PCG_PINF_SINGLE_EDGE) != 0);
            }
        }

        /// <summary>Writes this node's settings into the blob being built.</summary>
        public virtual void Write(GraphCook cook) { }

        /// <summary>Problems only this node can see; shown on the node and by the importer.</summary>
        public virtual void Check(Action<bool, string> report) { }

        /// <summary>An option's value, or default when the node has no such option.</summary>
        public T Get<T>(string option)
        {
            var o = GetNodeOptionByName(option);
            return o != null && o.TryGetValue(out T value) ? value : default;
        }

        protected static void Option<T>(IOptionDefinitionContext context, string name, string label, T value, bool onNode,
                                        string tooltip)
        {
            var option = context.AddOption<T>(name).WithDisplayName(label).WithDefaultValue(value);
            if (!string.IsNullOrEmpty(tooltip)) option.WithTooltip(tooltip);
            if (!onNode) option.ShowInInspectorOnly();
            option.Delayed();
            option.Build();
        }
    }
}
