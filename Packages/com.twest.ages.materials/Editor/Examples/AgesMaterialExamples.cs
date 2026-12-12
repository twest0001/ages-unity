// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.Materials.Editor
{
    /// <summary>Creates layered materials to start from: car paint, rusted metal, wet stone and velvet.</summary>
    public static class AgesMaterialExamples
    {
        const string Folder = "Assets/AgesMaterialExamples";

        [MenuItem("Tools/AGES/Materials/Create Example Materials")]
        public static void Create()
        {
            if (!AssetDatabase.IsValidFolder(Folder)) AssetDatabase.CreateFolder("Assets", "AgesMaterialExamples");

            var paint = Layer("Paint", LayerFeatures.Metallic,
                              (LayerAttribute.BaseColor, new Vector4(0.45f, 0.02f, 0.02f)),
                              (LayerAttribute.Metallic, new Vector4(0.6f, 0, 0)),
                              (LayerAttribute.Roughness, new Vector4(0.4f, 0, 0)));
            var flakes = Layer("Flakes", LayerFeatures.SecondLobe,
                               (LayerAttribute.BaseColor, Vector4.zero),
                               (LayerAttribute.F0, new Vector4(0.9f, 0.75f, 0.6f)),
                               (LayerAttribute.Roughness, new Vector4(0.25f, 0, 0)),
                               (LayerAttribute.Roughness2, new Vector4(0.6f, 0, 0)),
                               (LayerAttribute.Roughness2Weight, new Vector4(0.4f, 0, 0)));
            // A clear coat: no colour of its own, and a mean free path far larger than its thickness.
            var coat = Layer("ClearCoat", LayerFeatures.Subsurface,
                             (LayerAttribute.BaseColor, Vector4.zero),
                             (LayerAttribute.Roughness, new Vector4(0.05f, 0, 0)),
                             (LayerAttribute.MeanFreePath, new Vector4(10, 10, 10)),
                             (LayerAttribute.Thickness, new Vector4(0.0001f, 0, 0)));
            var rust = Layer("Rust", default,
                             (LayerAttribute.BaseColor, new Vector4(0.22f, 0.08f, 0.03f)),
                             (LayerAttribute.Roughness, new Vector4(0.85f, 0, 0)));

            var flakeAmount = Blend("FlakeAmount", MaskSource.Constant, 0.25f);
            var rustMask = Blend("RustByVertexColor", MaskSource.VertexColor, 1.0f);

            Material("CarPaint", new LayerEntry { layer = paint },
                     new LayerEntry { layer = flakes, blend = flakeAmount, op = LayerOperator.Horizontal },
                     new LayerEntry { layer = coat, op = LayerOperator.Vertical });
            Material("RustedMetal", new LayerEntry { layer = paint },
                     new LayerEntry { layer = rust, blend = rustMask, op = LayerOperator.Blend });

            // Wet stone: wet rock is darker and smoother than dry rock, and a thin clear film
            // on top reflects the sky.
            var stone = Layer("Stone", default,
                              (LayerAttribute.BaseColor, new Vector4(0.05f, 0.047f, 0.042f)),
                              (LayerAttribute.Roughness, new Vector4(0.4f, 0, 0)));
            var water = Layer("WaterFilm", LayerFeatures.Subsurface,
                              (LayerAttribute.BaseColor, Vector4.zero),
                              (LayerAttribute.Roughness, new Vector4(0.03f, 0, 0)),
                              (LayerAttribute.MeanFreePath, new Vector4(10, 10, 10)),
                              (LayerAttribute.Thickness, new Vector4(0.0001f, 0, 0)));
            // Water covers everything but the underside of the surface.
            var wetness = Blend("WetBySlope", MaskSource.Slope, 1.0f);
            wetness.slopeRange = new Vector2(-0.3f, 0.2f);
            Material("WetStone", new LayerEntry { layer = stone },
                     new LayerEntry { layer = water, blend = wetness, op = LayerOperator.Vertical });

            var velvet = Layer("Velvet", LayerFeatures.Fuzz,
                               (LayerAttribute.BaseColor, new Vector4(0.05f, 0.005f, 0.08f)),
                               (LayerAttribute.Roughness, new Vector4(0.9f, 0, 0)),
                               (LayerAttribute.FuzzAmount, new Vector4(1, 0, 0)),
                               (LayerAttribute.FuzzColor, new Vector4(0.45f, 0.2f, 0.7f)),
                               (LayerAttribute.FuzzRoughness, new Vector4(0.45f, 0, 0)));
            Material("Velvet", new LayerEntry { layer = velvet });
            AssetDatabase.SaveAssets();
        }

        static T Asset<T>(string name) where T : ScriptableObject
        {
            var asset = ScriptableObject.CreateInstance<T>();
            AssetDatabase.CreateAsset(asset, AssetDatabase.GenerateUniqueAssetPath($"{Folder}/{name}.asset"));
            return asset;
        }

        static AgesMaterialLayer Layer(string name, LayerFeatures features, params (LayerAttribute, Vector4)[] values)
        {
            var layer = Asset<AgesMaterialLayer>(name);
            layer.features = features;
            foreach (var (attribute, value) in values)
                layer.values.Add(new LayerValue { attribute = attribute, value = value });
            EditorUtility.SetDirty(layer);
            return layer;
        }

        static AgesMaterialBlend Blend(string name, MaskSource source, float weight)
        {
            var blend = Asset<AgesMaterialBlend>(name);
            blend.source = source;
            blend.weight = weight;
            EditorUtility.SetDirty(blend);
            return blend;
        }

        static void Material(string name, params LayerEntry[] entries)
        {
            var material = Asset<AgesLayeredMaterial>(name);
            material.entries = new List<LayerEntry>(entries);
            EditorUtility.SetDirty(material);
            AssetIds.Ensure(material);
        }
    }
}
