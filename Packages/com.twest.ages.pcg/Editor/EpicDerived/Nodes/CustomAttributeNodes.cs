// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Elements/*.h, Public/MeshSelectors/*.h (node settings, taken
//   through AGES's derived header native/systems/pcg/epic/include/ages/ages_pcg_nodes.h)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Hand-written parts of the generated filter and switch nodes.
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;

namespace Ages.Pcg.Editor
{
    internal static class Thresholds
    {
        public static void Define(Node.IOptionDefinitionContext context, string prefix, string label)
        {
            void Add<T>(string name, string display, T value, bool onNode, string tip)
            {
                var o = context.AddOption<T>(prefix + name).WithDisplayName(label + display).WithDefaultValue(value).WithTooltip(tip);
                if (!onNode) o.ShowInInspectorOnly();
                o.Delayed();
                o.Build();
            }
            Add("use_constant", " is a constant", false, true, "Off: read the threshold from the Filter input.");
            Add("type", " type", PcgValueType.Float, false, "Type of the constant.");
            Add("value", " value", "0", true, "The constant to compare against.");
            Add("attribute", " attribute", "", false, "Attribute selector on the Filter input.");
            Add("spatial", ": spatial query", false, false, "Look the threshold up at each point's position instead of by index.");
            Add("inclusive", " inclusive", true, false, "Range filters: whether the bound itself passes.");
        }

        public static AgesPcgFilterThreshold Write(GraphCook cook, PcgNode node, string prefix)
        {
            bool constant = node.Get<bool>(prefix + "use_constant");
            return new AgesPcgFilterThreshold
            {
                constant = constant
                    ? Constants.Write(cook, node.Get<PcgValueType>(prefix + "type"), node.Get<string>(prefix + "value"), "Threshold")
                    : default,
                use_constant = constant ? 1u : 0u,
                attribute_sel = cook.Selector(node, prefix + "attribute"),
                use_spatial_query = node.Get<bool>(prefix + "spatial") ? 1u : 0u,
                inclusive = node.Get<bool>(prefix + "inclusive") ? 1u : 0u,
            };
        }
    }

    internal partial class AttributeFilterNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context) => Thresholds.Define(context, "threshold_", "Threshold");

        partial void WriteCustom(GraphCook cook, ref AgesPcgAttributeFilterSettings s) =>
            s.threshold = Thresholds.Write(cook, this, "threshold_");
    }

    internal partial class AttributeFilterRangeNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context)
        {
            Thresholds.Define(context, "min_", "Minimum");
            Thresholds.Define(context, "max_", "Maximum");
        }

        partial void WriteCustom(GraphCook cook, ref AgesPcgAttributeFilterRangeSettings s)
        {
            s.min_threshold = Thresholds.Write(cook, this, "min_");
            s.max_threshold = Thresholds.Write(cook, this, "max_");
        }
    }

    internal partial class SwitchNode
    {
        const string OptionsOption = "options";

        partial void DefineCustomSettings(IOptionDefinitionContext context) =>
            Option(context, OptionsOption, "Options", "1, 2", true,
                   "Comma-separated values, one output each, plus Default.");

        public static string[] SplitOptions(string text) =>
            (text ?? "").Split(',').Select(t => t.Trim()).Where(t => t.Length > 0).Distinct().Take(32).ToArray();

        protected override void DefinePins(IPortDefinitionContext context)
        {
            PortTypes.AddInput(context, AgesPcgNodesH.AGES_PCG_LABEL_IN, AgesPcgH.AGES_PCG_DATA_ANY);
            foreach (var option in SplitOptions(Get<string>(OptionsOption)))
                if (option != AgesPcgNodesH.AGES_PCG_LABEL_DEFAULT)
                    PortTypes.AddOutput(context, option, AgesPcgH.AGES_PCG_DATA_ANY);
            PortTypes.AddOutput(context, AgesPcgNodesH.AGES_PCG_LABEL_DEFAULT, AgesPcgH.AGES_PCG_DATA_ANY);
        }

        partial void WriteCustom(GraphCook cook, ref AgesPcgSwitchSettings s)
        {
            var options = SplitOptions(cook.Value<string>(this, OptionsOption))
                .Where(o => o != AgesPcgNodesH.AGES_PCG_LABEL_DEFAULT).ToArray();
            if (s.selection_mode == AgesPcgNodesH.AGES_PCG_SWITCH_STRING)
                s.options_offset = cook.Builder.Data(options.Select(o => cook.Builder.Text(o)).ToArray());
            else
            {
                var values = new int[options.Length];
                for (int i = 0; i < options.Length; i++)
                    if (!int.TryParse(options[i], out values[i]))
                        cook.Error($"Switch option \"{options[i]}\" is not a whole number; pick the string mode for names.");
                s.options_offset = cook.Builder.Data(values);
            }
            s.option_count = (uint)options.Length;
            foreach (var option in options)
                cook.Builder.AddPin(cook.Index, option, true, AgesPcgH.AGES_PCG_DATA_ANY);
            cook.Builder.AddPin(cook.Index, AgesPcgNodesH.AGES_PCG_LABEL_DEFAULT, true, AgesPcgH.AGES_PCG_DATA_ANY);
        }
    }
}
