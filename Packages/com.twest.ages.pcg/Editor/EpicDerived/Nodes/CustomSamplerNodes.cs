// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Elements/*.h, Public/MeshSelectors/*.h (node settings, taken
//   through AGES's derived header native/systems/pcg/epic/include/ages/ages_pcg_nodes.h)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Hand-written parts of the generated sampler and ray nodes.
using System.Collections.Generic;
using Unity.GraphToolkit.Editor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal partial class SplineSamplerNode
    {
        const string Falloff = "interior_falloff";

        static readonly (string option, string label, uint flag)[] s_Outputs =
        {
            ("write_direction_delta", "Write direction delta", AgesPcgNodesH.AGES_PCG_SPLINE_OUT_DIRECTION_DELTA),
            ("write_curvature", "Write curvature", AgesPcgNodesH.AGES_PCG_SPLINE_OUT_CURVATURE),
            ("write_segment_index", "Write segment index", AgesPcgNodesH.AGES_PCG_SPLINE_OUT_SEGMENT_INDEX),
            ("write_subsegment", "Write subsegment index", AgesPcgNodesH.AGES_PCG_SPLINE_OUT_SUBSEGMENT),
            ("write_tangents", "Write tangents", AgesPcgNodesH.AGES_PCG_SPLINE_OUT_TANGENTS),
            ("write_alpha", "Write alpha", AgesPcgNodesH.AGES_PCG_SPLINE_OUT_ALPHA),
            ("write_distance", "Write distance", AgesPcgNodesH.AGES_PCG_SPLINE_OUT_DISTANCE),
            ("write_input_key", "Write input key", AgesPcgNodesH.AGES_PCG_SPLINE_OUT_INPUT_KEY),
        };

        partial void DefineCustomSettings(IOptionDefinitionContext context)
        {
            context.AddOption<AnimationCurve>(Falloff).WithDisplayName("Interior density falloff")
                   .WithDefaultValue(new AnimationCurve()).ShowInInspectorOnly().Build();
            foreach (var o in s_Outputs)
                Option(context, o.option, o.label, false, false, "Adds the attribute to the points.");
        }

        partial void WriteCustom(GraphCook cook, ref AgesPcgSplineSamplerSettings s)
        {
            var curve = Get<AnimationCurve>(Falloff);
            if (curve != null && curve.length > 0)
            {
                var keys = new List<float>();
                foreach (var key in curve.keys)
                {
                    keys.Add(key.time);
                    keys.Add(key.value);
                }
                s.falloff_curve_offset = cook.Builder.Data(keys.ToArray());
                s.falloff_curve_keys = (uint)curve.length;
            }
            foreach (var o in s_Outputs)
                if (Get<bool>(o.option)) s.compute_flags |= o.flag;
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal partial class MeshSamplerNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context)
        {
            Option(context, "color_as_density", "Colour channel as density", false, false, "");
            Option(context, "extract_uv", "Write UVs", false, false, "");
            Option(context, "triangle_ids", "Write triangle ids", false, false, "");
        }

        partial void WriteCustom(GraphCook cook, ref AgesPcgMeshSamplerSettings s) =>
            s.flags = (Get<bool>("color_as_density") ? AgesPcgNodesH.AGES_PCG_MESHSAMPLE_COLOR_AS_DENSITY : 0) |
                      (Get<bool>("extract_uv") ? AgesPcgNodesH.AGES_PCG_MESHSAMPLE_EXTRACT_UV : 0) |
                      (Get<bool>("triangle_ids") ? AgesPcgNodesH.AGES_PCG_MESHSAMPLE_TRIANGLE_IDS : 0);
    }

    internal static class RayOptions
    {
        public static void Define(Node.IOptionDefinitionContext context)
        {
            context.AddOption<LayerMask>("layer_mask").WithDisplayName("Layers").WithDefaultValue((LayerMask)~0)
                   .WithTooltip("Collider layers the rays hit.").Build();
            context.AddOption<bool>("ignore_backfaces").WithDisplayName("Ignore back faces").WithDefaultValue(false)
                   .ShowInInspectorOnly().Build();
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal partial class WorldRaycastNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context) => RayOptions.Define(context);

        partial void WriteCustom(GraphCook cook, ref AgesPcgWorldRaycastSettings s)
        {
            s.layer_mask = unchecked((uint)Get<LayerMask>("layer_mask").value);
            s.query_flags = Get<bool>("ignore_backfaces") ? AgesPcgH.AGES_PCG_QUERY_IGNORE_BACKFACES : 0;
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal partial class WorldRayHitNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context) => RayOptions.Define(context);

        partial void WriteCustom(GraphCook cook, ref AgesPcgWorldRayHitSettings s)
        {
            s.layer_mask = unchecked((uint)Get<LayerMask>("layer_mask").value);
            s.query_flags = Get<bool>("ignore_backfaces") ? AgesPcgH.AGES_PCG_QUERY_IGNORE_BACKFACES : 0;
        }
    }
}
