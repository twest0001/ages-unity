// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Terrain.Editor
{
    /// <summary>Terrain layout, layers and the size the heightfield will have.</summary>
    [CustomEditor(typeof(AgesTerrainAsset)), CanEditMultipleObjects]
    public sealed class AgesTerrainAssetInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var layout = new AgesSection("Layout", "ages.terrain.asset.layout");
            foreach (string f in new[] { "componentsX", "componentsY", "subsections", "subsectionVerts", "spacing", "heightStep" }) layout.Add(Field(f));
            var stats = new StatsPanel();
            layout.Add(stats);
            body.Add(layout);
            var layers = new AgesSection("Layers", "ages.terrain.asset.layers");
            layers.Add(Field("layers"));
            body.Add(layers);

            void Refresh()
            {
                var a = (AgesTerrainAsset)target;
                stats.Set("Grid", $"{a.GridX} x {a.GridY} samples");
                stats.Set("Extent", $"{(a.GridX - 1) * a.spacing:0.#} x {(a.GridY - 1) * a.spacing:0.#} m");
                stats.Set("Height range", $"{65535 * a.heightStep:0.#} m");
                stats.Set("Layers", a.LayerCount.ToString());
            }
            Refresh();
            body.TrackSerializedObjectValue(serializedObject, _ => Refresh());
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var a = (AgesTerrainAsset)target;
            if (!a.IsValidLayout)
                yield return AgesIssue.Error("The layout is not valid: sub-section vertices must be a power of two from 8 to 256, " +
                                             "spacing and height step positive, and the atlas and layer counts within the limits.", a);
            if (a.layers != null)
                for (int i = 0; i < a.layers.Length; i++)
                    if (!a.layers[i]) yield return AgesIssue.Warning($"Layer {i} is empty: assign a Terrain Layer, or the paint index shows nothing.", a).At("layers");
        }
    }

    /// <summary>One paintable terrain layer: textures, tiling and blend.</summary>
    [CustomEditor(typeof(AgesTerrainLayer)), CanEditMultipleObjects]
    public sealed class AgesTerrainLayerInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var l = (AgesTerrainLayer)target;
            if (!l.albedo) yield return AgesIssue.Warning("No albedo texture: the layer paints in its tint only.", l).At("albedo");
            if (l.tiling <= 0f)
                yield return AgesIssue.Error("Tiling must be above zero.", l).At("tiling")
                    .WithFix("Set 4 m", () => AgesUndo.Modify(l, "Set tiling", () => l.tiling = 4f));
            if (l.blend == AgesTerrainBlend.Height && !l.mask)
                yield return AgesIssue.Warning("Height blending reads the mask texture's blue channel, and there is none: assign a mask texture, or choose another blend mode.", l).At("mask");
        }
    }
}
