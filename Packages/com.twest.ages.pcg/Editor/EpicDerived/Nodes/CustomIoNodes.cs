// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Elements/*.h, Public/MeshSelectors/*.h (node settings, taken
//   through AGES's derived header native/systems/pcg/epic/include/ages/ages_pcg_nodes.h)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Hand-written parts of the generated nodes: fields that are masks, arrays or typed constants.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Unity.GraphToolkit.Editor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>Type of a constant typed into a node.</summary>
    internal enum PcgValueType { Float, Double, Integer, Boolean, Vector3, String }

    internal static class Constants
    {
        static bool Number(string text, out double value) =>
            double.TryParse((text ?? "").Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out value);

        /// <summary>The numbers of "1, 2.5 3".</summary>
        public static List<double> Numbers(string text)
        {
            var values = new List<double>();
            foreach (var part in (text ?? "").Split(new[] { ' ', ',', '\t' }, StringSplitOptions.RemoveEmptyEntries))
                if (Number(part, out double v)) values.Add(v);
                else values.Add(double.NaN);
            return values;
        }

        public static bool TryParse(PcgValueType type, string text)
        {
            switch (type)
            {
                case PcgValueType.String: return true;
                case PcgValueType.Boolean:
                    return text == "true" || text == "false" || text == "0" || text == "1";
                case PcgValueType.Vector3:
                    var v = Numbers(text);
                    return v.Count == 3 && !v.Any(double.IsNaN);
                case PcgValueType.Integer: return int.TryParse((text ?? "").Trim(), out _);
                default: return Number(text, out _);
            }
        }

        /// <summary>Stores the value in the settings section and describes it.</summary>
        public static AgesPcgConstant Write(GraphCook cook, PcgValueType type, string text, string what)
        {
            if (!TryParse(type, text)) cook.Error($"{what}: \"{text}\" is not a {type} value.");
            var b = cook.Builder;
            Number(text, out double n);
            switch (type)
            {
                case PcgValueType.Double:
                    return new AgesPcgConstant { type = AgesPcgH.AGES_PCG_ATTR_F64, offset = b.Data(new[] { n }) };
                case PcgValueType.Integer:
                    int.TryParse((text ?? "").Trim(), out int i);
                    return new AgesPcgConstant { type = AgesPcgH.AGES_PCG_ATTR_I32, offset = b.Data(new[] { i }) };
                case PcgValueType.Boolean:
                    uint flag = text == "true" || text == "1" ? 1u : 0u;
                    return new AgesPcgConstant { type = AgesPcgH.AGES_PCG_ATTR_BOOL, offset = b.Data(new[] { flag }) };
                case PcgValueType.Vector3:
                    var v = Numbers(text);
                    while (v.Count < 3) v.Add(0);
                    return new AgesPcgConstant { type = AgesPcgH.AGES_PCG_ATTR_VEC3, offset = b.Data(new[] { v[0], v[1], v[2] }) };
                case PcgValueType.String:
                    return new AgesPcgConstant { type = AgesPcgH.AGES_PCG_ATTR_STRING, offset = b.Data(new[] { b.Text(text ?? "") }) };
                default:
                    return new AgesPcgConstant { type = AgesPcgH.AGES_PCG_ATTR_F32, offset = b.Data(new[] { (float)n }) };
            }
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal unsafe partial class GetSourcesNode
    {
        static readonly (string option, string label, uint mask, bool on)[] s_Kinds =
        {
            ("from_surfaces", "Surfaces (terrain)", AgesPcgH.AGES_PCG_DATA_HEIGHTFIELD, true),
            ("from_splines", "Splines", AgesPcgH.AGES_PCG_DATA_SPLINE, true),
            ("from_volumes", "Volumes", AgesPcgH.AGES_PCG_DATA_VOLUME, true),
            ("from_meshes", "Meshes", AgesPcgH.AGES_PCG_DATA_MESH, true),
            ("from_points", "Point sets", AgesPcgH.AGES_PCG_DATA_POINT, true),
            ("from_params", "Parameter sets", AgesPcgH.AGES_PCG_DATA_PARAM, false),
        };

        partial void DefineCustomSettings(IOptionDefinitionContext context)
        {
            Option(context, "tags", "Tags", "", true, "Comma-separated source tags. Empty: every source of these kinds.");
            foreach (var k in s_Kinds)
                Option(context, k.option, k.label, k.on, false, "Return sources of this kind.");
        }

        uint KindMask()
        {
            uint mask = 0;
            bool allSpatial = true;
            foreach (var k in s_Kinds)
            {
                bool on = Get<bool>(k.option);
                if (on) mask |= k.mask;
                else if (k.mask != AgesPcgH.AGES_PCG_DATA_PARAM) allSpatial = false;
            }
            // "Everything spatial" includes kinds a later library adds.
            if (allSpatial) mask |= AgesPcgH.AGES_PCG_DATA_SPATIAL;
            return mask;
        }

        protected override void DefinePins(IPortDefinitionContext context) =>
            PortTypes.AddOutput(context, AgesPcgNodesH.AGES_PCG_LABEL_OUT, KindMask());

        public static string[] SplitTags(string text) =>
            (text ?? "").Split(',').Select(t => t.Trim()).Where(t => t.Length > 0).ToArray();

        partial void WriteCustom(GraphCook cook, ref AgesPcgGetSourcesSettings s)
        {
            s.kind_mask = KindMask();
            if (s.kind_mask == 0) cook.Error("Pick at least one kind of source.");
            var tags = SplitTags(cook.Value<string>(this, "tags"));
            if (tags.Length > AgesPcgH.AGES_PCG_MAX_SOURCE_TAGS)
                cook.Warning($"Only the first {AgesPcgH.AGES_PCG_MAX_SOURCE_TAGS} tags are used.");
            int count = Math.Min(tags.Length, (int)AgesPcgH.AGES_PCG_MAX_SOURCE_TAGS);
            s.tag_count = (uint)count;
            for (int i = 0; i < count; i++) s.tags[i] = cook.NameId(tags[i]);
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal partial class GetParamNode
    {
        public override void Check(Action<bool, string> report)
        {
            if (string.IsNullOrEmpty(Get<string>("param_name"))) report(true, "Name the graph parameter to read.");
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal unsafe partial class CreatePointsNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context)
        {
            context.AddOption<string>("points").WithDisplayName("Points").WithDefaultValue("0 0 0")
                   .WithTooltip("One point per line: x y z, in metres.").AsTextArea(2, 10).Delayed().Build();
            Option(context, "point_extents", "Point extents", new Vector3(0.5f, 0.5f, 0.5f), false, "Half size of each point's bounds, metres.");
        }

        partial void WriteCustom(GraphCook cook, ref AgesPcgCreatePointsSettings s)
        {
            var extents = cook.Value<Vector3>(this, "point_extents");
            var points = new List<AgesPcgPoint>();
            var lines = (cook.Value<string>(this, "points") ?? "").Split(new[] { '\n', ';' }, StringSplitOptions.RemoveEmptyEntries);
            foreach (var line in lines)
            {
                if (line.Trim().Length == 0) continue;
                var v = Constants.Numbers(line);
                if (v.Count != 3 || v.Any(double.IsNaN))
                {
                    cook.Error($"Points: \"{line.Trim()}\" is not three numbers.");
                    continue;
                }
                var p = new AgesPcgPoint
                {
                    transform = new AgesPcgDtransform
                    {
                        rot = new AgesPcgDquat { w = 1 },
                        pos = new AgesPcgDvec3 { x = v[0], y = v[1], z = v[2] },
                        scale = GraphCook.Dvec(Vector3.one),
                    },
                    bounds_min = GraphCook.Dvec(-extents),
                    bounds_max = GraphCook.Dvec(extents),
                    density = 1,
                    steepness = 0.5f,
                    seed = unchecked((int)((uint)points.Count * 196314165u + 907633515u)),
                };
                for (int c = 0; c < 4; c++) p.color[c] = 1;
                points.Add(p);
            }
            s.points_offset = cook.Builder.Data(points.ToArray());
            s.point_count = (uint)points.Count;
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal partial class CreateAttributeNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context)
        {
            Option(context, "value_type", "Type", PcgValueType.Float, true, "");
            Option(context, "value", "Value", "0", true, "A number, true/false, three numbers, or text.");
        }

        partial void WriteCustom(GraphCook cook, ref AgesPcgCreateAttributeSettings s) =>
            s.value = Constants.Write(cook, cook.Value<PcgValueType>(this, "value_type"), cook.Value<string>(this, "value"), "Value");

        public override void Check(Action<bool, string> report)
        {
            if (string.IsNullOrEmpty(Get<string>("output_name"))) report(true, "Name the attribute to create.");
        }
    }

    internal partial class SubgraphNode
    {
        const string GraphOption = "graph";

        partial void DefineCustomSettings(IOptionDefinitionContext context) =>
            context.AddOption<ProceduralGraphAsset>(GraphOption).WithDisplayName("Graph")
                   .WithTooltip("The procedural graph to run here.").Build();

        protected override void DefinePins(IPortDefinitionContext context)
        {
            PortTypes.AddInput(context, AgesPcgNodesH.AGES_PCG_LABEL_IN, AgesPcgH.AGES_PCG_DATA_ANY);
            PortTypes.AddOutput(context, AgesPcgNodesH.AGES_PCG_LABEL_OUT, AgesPcgH.AGES_PCG_DATA_ANY);
        }

        partial void WriteCustom(GraphCook cook, ref AgesPcgSubgraphSettings s)
        {
            cook.Builder.AddPin(cook.Index, AgesPcgNodesH.AGES_PCG_LABEL_IN, false, AgesPcgH.AGES_PCG_DATA_ANY);
            cook.Builder.AddPin(cook.Index, AgesPcgNodesH.AGES_PCG_LABEL_OUT, true, AgesPcgH.AGES_PCG_DATA_ANY);
            var asset = Get<ProceduralGraphAsset>(GraphOption);
            if (asset == null)
            {
                cook.Error("Pick the graph to run.");
                return;
            }
            s.graph_asset_id = asset.assetId;
            if (!cook.Result.Subgraphs.Contains(asset)) cook.Result.Subgraphs.Add(asset);
            string path = UnityEditor.AssetDatabase.GetAssetPath(asset);
            if (!string.IsNullOrEmpty(path)) cook.Result.Dependencies.Add(path);
        }
    }
}
