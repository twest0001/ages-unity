// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.Cloth.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Cloth.Editor
{
    /// <summary>
    /// The one batch run with every Unity check:
    /// -executeMethod Ages.Cloth.Editor.ClothValidation.RunAll
    /// The sample scenes come from Assets/AgesSamples/Cloth, a committed mirror of Samples~/ClothSample
    /// (scripts/sync_cloth_sample.sh keeps it in step).
    /// </summary>
    public static class ClothValidation
    {
        public static void RunAll()
        {
            bool ok = Run();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>Every check of <see cref="RunAll"/> without leaving the editor.</summary>
        public static bool Run()
        {
            bool ok = Check("bindings.struct_sizes", StructSizes);
            ok &= Check("config.round_trip", SettingsRoundTrip);
            ok &= AgesClothValidator.RunAll(Enumerable.Empty<AgesClothAsset>());
            ok &= Check("editor.asset_creation", AssetCreation);
            ok &= Check("editor.weight_painting", WeightPainting);
            ok &= Check("editor.shape_fitting", ShapeFitting);
            ok &= Check("editor.unity_cloth_import", UnityClothImport);
            ok &= AgesEditorAudit.Print(ClothSystem.Package);
            ok &= Samples();
            Debug.Log(ok ? "AGES-PASS cloth.validation" : "AGES-FAIL cloth.validation");
            return ok;
        }

        static bool Check(string name, Func<string> test)
        {
            string problem;
            try { problem = test(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                problem = e.Message;
            }
            Debug.Log(problem == null ? "AGES-PASS cloth." + name : $"AGES-FAIL cloth.{name}: {problem}");
            return problem == null;
        }

        static bool Samples()
        {
            var type = Type.GetType("Ages.Cloth.Samples.ClothSampleValidation, Ages.Cloth.Samples.Editor");
            if (type == null)
            {
                Debug.Log("AGES-FAIL cloth.samples: Assets/AgesSamples/Cloth is missing; run scripts/sync_cloth_sample.sh");
                return false;
            }
            return (bool)type.GetMethod("RunAll").Invoke(null, null);
        }

        static unsafe string StructSizes()
        {
            foreach (var (name, type, size) in AgesClothH.Structs)
                if (size != 0 && System.Runtime.InteropServices.Marshal.SizeOf(type) != size)
                    return $"{name} is {System.Runtime.InteropServices.Marshal.SizeOf(type)} bytes, the header says {size}";
            return null;
        }

        static string SettingsRoundTrip()
        {
            var config = ClothSystem.DefaultConfig();
            var settings = ScriptableObject.CreateInstance<AgesClothSettings>();
            var back = ScriptableObject.CreateInstance<AgesClothSettings>();
            try
            {
                // Every field written out and read in again gives the same settings.
                settings.ReadFrom(config);
                var copy = config;
                settings.Apply(ref copy);
                back.ReadFrom(copy);
                if (JsonUtility.ToJson(settings) != JsonUtility.ToJson(back)) return "settings change on a round trip";
                // A fresh asset holds the library's defaults.
                var fresh = ScriptableObject.CreateInstance<AgesClothSettings>();
                var defaults = JsonUtility.ToJson(fresh);
                Object.DestroyImmediate(fresh);
                return Same(defaults, JsonUtility.ToJson(settings))
                    ? null
                    : "the settings defaults differ from config_default:\n" + defaults + "\n" + JsonUtility.ToJson(settings);
            }
            finally
            {
                Object.DestroyImmediate(settings);
                Object.DestroyImmediate(back);
            }
        }

        /// <summary>JSON equality up to float rounding (unit conversion goes through float).</summary>
        static bool Same(string a, string b)
        {
            var number = new System.Text.RegularExpressions.Regex(@"-?\d+(\.\d+)?([eE][-+]?\d+)?");
            if (number.Replace(a, "#") != number.Replace(b, "#")) return false;
            var x = number.Matches(a);
            var y = number.Matches(b);
            for (int i = 0; i < x.Count; i++)
            {
                double p = double.Parse(x[i].Value, System.Globalization.CultureInfo.InvariantCulture);
                double q = double.Parse(y[i].Value, System.Globalization.CultureInfo.InvariantCulture);
                if (Math.Abs(p - q) > 1e-4 * Math.Max(1, Math.Abs(p))) return false;
            }
            return true;
        }

        /// <summary>A 9 by 9 sheet on two bones, one metre square, hanging from its top edge.</summary>
        sealed class Sheet : IDisposable
        {
            public readonly GameObject Root = new GameObject("cloth test sheet");
            public readonly SkinnedMeshRenderer Renderer;
            readonly Mesh _mesh;

            public Sheet()
            {
                var upper = new GameObject("upper").transform;
                var lower = new GameObject("lower").transform;
                upper.SetParent(Root.transform, false);
                upper.localPosition = new Vector3(0, 1, 0);
                lower.SetParent(upper, false);
                lower.localPosition = new Vector3(0, -0.5f, 0);

                const int n = 9;
                var vertices = new Vector3[n * n];
                var weights = new BoneWeight[n * n];
                var colors = new Color32[n * n];
                var triangles = new List<int>();
                for (int r = 0; r < n; r++)
                    for (int c = 0; c < n; c++)
                    {
                        int i = r * n + c;
                        vertices[i] = new Vector3(c / (n - 1f) - 0.5f, 1 - r / (n - 1f), 0);
                        weights[i] = new BoneWeight { boneIndex0 = r < n / 2 ? 0 : 1, weight0 = 1 };
                        colors[i] = new Color32((byte)(255 * r / (n - 1)), 0, 0, 255);
                        if (r + 1 < n && c + 1 < n) triangles.AddRange(new[] { i, i + 1, i + n, i + 1, i + n + 1, i + n });
                    }
                _mesh = new Mesh { name = "cloth test sheet", vertices = vertices, triangles = triangles.ToArray() };
                _mesh.colors32 = colors;
                _mesh.boneWeights = weights;
                _mesh.bindposes = new[] { upper.worldToLocalMatrix, lower.worldToLocalMatrix };
                _mesh.RecalculateNormals();
                var go = new GameObject("mesh");
                go.transform.SetParent(Root.transform, false);
                Renderer = go.AddComponent<SkinnedMeshRenderer>();
                Renderer.sharedMesh = _mesh;
                Renderer.bones = new[] { upper, lower };
                Renderer.rootBone = upper;
            }

            public void Dispose()
            {
                Object.DestroyImmediate(Root);
                Object.DestroyImmediate(_mesh);
            }
        }

        static string AssetCreation()
        {
            using (var sheet = new Sheet())
            {
                var asset = CreateClothAssetWindow.Create(sheet.Renderer, ClothBuildOptions.Default, ClothPreset.Cape);
                try
                {
                    if (!asset.IsCooked) return "cook failed: " + asset.CookError;
                    if (asset.lods.Count != 1 || asset.lods[0].VertexCount != 81) return "the welded sim mesh is wrong";
                    if (asset.BindingCount != 1 || asset.render.VertexCount != 81) return "the render binding is missing";
                    var issues = AgesClothValidator.Check(asset);
                    var error = issues.FirstOrDefault(i => i.Severity == AgesSeverity.Error);
                    if (error != null) return error.Message;
                    var first = asset.Cooked;
                    if (!asset.Cook() || !first.SequenceEqual(asset.Cooked)) return "cooking twice gives different bytes";
                    return null;
                }
                finally
                {
                    Object.DestroyImmediate(asset.defaultSettings);
                    Object.DestroyImmediate(asset);
                }
            }
        }

        static string WeightPainting()
        {
            var lod = new ClothSimLod
            {
                positions = new[] { new Vector3(0, 1, 0), new Vector3(1, 1, 0), new Vector3(0, 0, 0), new Vector3(1, 0, 0) },
                triangles = new[] { 0, 1, 2, 1, 3, 2 },
            };
            int drag = AgesClothConfigH.AGES_CLOTH_MAP_DRAG;
            ClothPaint.Fill(lod, drag, 2);
            if (lod.FindMap(drag).values.Any(v => v != 1)) return "fill does not clamp to [0, 1]";
            ClothPaint.Gradient(lod, drag, new Vector3(0, 1, 0), 1, Vector3.zero, 0);
            var values = lod.FindMap(drag).values;
            if (values[0] != 1 || values[2] != 0) return "the gradient does not run from the first value to the second";
            ClothPaint.Smooth(lod, drag, 1);
            if (!(values.Length == 4 && lod.FindMap(drag).values[0] < 1 && lod.FindMap(drag).values[2] > 0))
                return "smoothing does not pull neighbours together";
            ClothPaint.Brush(lod, drag, new Vector3(0, 1, 0), 0.5f, 0, 1);
            return lod.FindMap(drag).values[0] == 0 ? null : "the brush centre does not reach the value";
        }

        static string ShapeFitting()
        {
            var points = new List<Vector3>();
            for (int i = 0; i <= 10; i++)
                for (int a = 0; a < 12; a++)
                {
                    float angle = a * Mathf.PI / 6;
                    points.Add(new Vector3(Mathf.Cos(angle) * 0.1f, i * 0.1f, Mathf.Sin(angle) * 0.1f));
                }
            if (!ClothShapeTools.TryFit(points, Vector3.up, out var fit)) return "no fit";
            if (Mathf.Abs(fit.radius - 0.1f) > 0.002f || Mathf.Abs(fit.length - 0.8f) > 0.005f ||
                (fit.center - new Vector3(0, 0.5f, 0)).magnitude > 0.005f)
                return $"wrong capsule: centre {fit.center}, radius {fit.radius}, length {fit.length}";
            using (var sheet = new Sheet())
            {
                sheet.Renderer.bones[0].gameObject.AddComponent<BoxCollider>();
                var shapes = ClothShapeTools.FromColliders(sheet.Root.transform);
                return shapes.Count == 1 && shapes[0].type == ClothShapeType.Box ? null : "the box collider was not converted";
            }
        }

        static string UnityClothImport()
        {
            using (var sheet = new Sheet())
            {
                var options = ClothBuildOptions.Default;
                options.pin = ClothPinMode.None;
                var asset = CreateClothAssetWindow.Create(sheet.Renderer, options, ClothPreset.Default);
                try
                {
                    var cloth = sheet.Renderer.gameObject.AddComponent<UnityEngine.Cloth>();
                    var coefficients = cloth.coefficients;
                    for (int i = 0; i < coefficients.Length; i++)
                    {
                        coefficients[i].maxDistance = i < 9 ? 0 : 0.25f;
                        coefficients[i].collisionSphereDistance = float.MaxValue;
                    }
                    cloth.coefficients = coefficients;
                    cloth.bendingStiffness = 0.5f;
                    ClothImport.FromUnityCloth(asset, asset.defaultSettings, cloth);
                    var max = asset.lods[0].FindMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE);
                    if (max == null || max.values.Count(v => v == 0) != 9 || max.values.Count(v => v == 0.25f) != 72)
                        return "the max distance map does not match the coefficients";
                    if (asset.defaultSettings.bendingStiffness.low != 0.5f) return "the stiffness was not copied";
                    ClothImport.FromVertexColors(asset, 0, AgesClothConfigH.AGES_CLOTH_MAP_DRAG, 1);
                    var drag = asset.lods[0].FindMap(AgesClothConfigH.AGES_CLOTH_MAP_DRAG).values;
                    return drag.Min() == 0 && drag.Max() == 1 ? null : "the vertex colour map is wrong";
                }
                finally
                {
                    Object.DestroyImmediate(asset.defaultSettings);
                    Object.DestroyImmediate(asset);
                }
            }
        }
    }
}
