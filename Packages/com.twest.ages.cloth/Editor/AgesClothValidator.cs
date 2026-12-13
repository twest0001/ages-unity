// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Cloth.EditorTools
{
    /// <summary>Checks cloth assets, settings, shapes and components.</summary>
    public static class AgesClothValidator
    {
        public static List<AgesIssue> Check(AgesClothAsset asset)
        {
            var issues = new List<AgesIssue>();
            if (!asset)
            {
                issues.Add(AgesIssue.Error("There is no cloth asset: select one in the Project window."));
                return issues;
            }
            void Error(string m) => issues.Add(AgesIssue.Error($"{asset.name}: {m}", asset));

            if (asset.lods.Count == 0 || asset.lods.Count > AgesClothH.AGES_CLOTH_MAX_LODS)
                Error($"needs 1 to {AgesClothH.AGES_CLOTH_MAX_LODS} sim LODs, has {asset.lods.Count}.");
            if (asset.boneNames.Length == 0 || asset.boneNames.Length != asset.bindPoses.Length)
                Error("bone names and bind poses do not match. Create the asset again.");
            else if (asset.referenceBone < 0 || asset.referenceBone >= asset.boneNames.Length)
                Error("the reference bone is out of range.");
            for (int l = 0; l < asset.lods.Count; l++) CheckLod(asset, l, Error);

            var render = asset.render;
            if (render.VertexCount > 0 && (render.positions.Length != render.VertexCount || render.normals.Length != render.VertexCount))
                Error("the render data arrays have different sizes. Create the asset again.");

            if (!string.IsNullOrEmpty(asset.CookError)) Error("cooking failed: " + asset.CookError);
            else if (!asset.IsCooked)
                issues.Add(AgesIssue.Error($"{asset.name}: not cooked.", asset).WithFix("Cook", () => CookAndSave(asset)));
            else
            {
                if (asset.IsStale)
                    issues.Add(AgesIssue.Warning($"{asset.name}: the inputs changed since the last cook.", asset)
                        .WithFix("Cook", () => CookAndSave(asset)));
                CheckBlobs(asset, Error);
            }
            return issues;
        }

        static void CheckLod(AgesClothAsset asset, int l, Action<string> error)
        {
            var lod = asset.lods[l];
            int n = lod.VertexCount;
            if (n == 0 || lod.triangles.Length == 0 || lod.triangles.Length % 3 != 0)
            {
                error($"LOD {l} has no triangles.");
                return;
            }
            if (lod.triangles.Any(i => i < 0 || i >= n)) error($"LOD {l} has a triangle index out of range.");
            if (lod.influenceCounts.Length != n) error($"LOD {l} has bone weights for {lod.influenceCounts.Length} of {n} vertices.");
            else
            {
                int total = 0;
                foreach (byte c in lod.influenceCounts) total += c;
                if (total != lod.influenceBones.Length || total != lod.influenceWeights.Length)
                    error($"LOD {l} has inconsistent bone weight lists.");
                else if (lod.influenceBones.Any(b => b >= asset.boneNames.Length))
                    error($"LOD {l} has a bone index out of range.");
            }
            foreach (var map in lod.maps)
            {
                string name = ClothPaint.TargetName(map.target);
                if (map.values.Length != n) error($"LOD {l} map {name} has {map.values.Length} values for {n} vertices.");
                else if (map.values.Any(v => float.IsNaN(v) || float.IsInfinity(v) || v < 0 ||
                                             !ClothPaint.IsDistance(map.target) && v > 1.0001f))
                    error($"LOD {l} map {name} has values outside {(ClothPaint.IsDistance(map.target) ? "[0, ∞)" : "[0, 1]")}.");
            }
            if (lod.maps.Select(m => m.target).Distinct().Count() != lod.maps.Count) error($"LOD {l} has two maps for one target.");
        }

        /// <summary>The cooked blobs as the library sees them: valid, and the bindings made for this asset.</summary>
        static void CheckBlobs(AgesClothAsset asset, Action<string> error)
        {
            var acquired = new List<ulong>();
            try
            {
                var info = Register(asset.Cooked, false, acquired);
                if (info.kind != AgesClothH.AGES_CLOTH_BLOB_ASSET || info.lod_count != asset.lods.Count ||
                    info.bone_count != asset.boneNames.Length)
                    error("the cooked asset does not match the asset's LODs and bones. Cook it again.");
                if (asset.render.VertexCount > 0 && asset.BindingCount != asset.lods.Count)
                    error($"has {asset.BindingCount} render bindings for {asset.lods.Count} LODs. Cook it again.");
                for (int l = 0; l < asset.BindingCount; l++)
                {
                    var binding = Register(asset.Binding(l), true, acquired);
                    if (binding.kind != AgesClothH.AGES_CLOTH_BLOB_BINDING || binding.asset_hash != info.content_hash)
                        error($"render binding {l} was cooked for another asset. Cook it again.");
                }
            }
            catch (Exception e)
            {
                error("the library rejects the cooked data: " + e.Message);
            }
            finally
            {
                for (int i = acquired.Count - 1; i >= 0; i--) ClothSystem.Release(acquired[i]);
            }
        }

        static unsafe AgesClothAssetInfo Register(byte[] bytes, bool binding, List<ulong> acquired)
        {
            ulong id = ClothSystem.Acquire(bytes, binding);
            acquired.Add(id);
            var info = new AgesClothAssetInfo { size = (uint)sizeof(AgesClothAssetInfo), version = AgesClothH.AGES_CLOTH_DESC_VERSION };
            var system = ClothSystem.Handle;
            AgesCore.Check(system.Api.asset_info(system.Context, id, &info), "cloth asset_info");
            return info;
        }

        public static void CookAndSave(AgesClothAsset asset)
        {
            Undo.RecordObject(asset, "Cook cloth asset");
            asset.Cook();
            EditorUtility.SetDirty(asset);
            AssetDatabase.SaveAssetIfDirty(asset);
        }

        public static List<AgesIssue> Check(AgesClothSettings s)
        {
            var issues = new List<AgesIssue>();
            if (!s) return issues;
            void Error(bool bad, string m)
            {
                if (bad) issues.Add(AgesIssue.Error($"{s.name}: {m}", s));
            }
            void Unit(ClothWeighted w, string field) =>
                Error(!(w.low >= 0 && w.low <= 1 && w.high >= 0 && w.high <= 1), $"{field} must be between 0 and 1.");

            Error(!(s.density > 0) || !(s.uniformMass > 0) || !(s.totalMass > 0), "masses and density must be above 0.");
            Unit(s.edgeStiffness, "Edge stiffness");
            Unit(s.bendingStiffness, "Bending stiffness");
            Unit(s.areaStiffness, "Area stiffness");
            Unit(s.tetherStiffness, "Tether stiffness");
            Unit(s.drag, "Drag");
            Unit(s.lift, "Lift");
            Unit(s.animDriveStiffness, "Anim drive stiffness");
            Error(!(s.collisionThickness >= 0) || !(s.friction >= 0), "thickness and friction cannot be negative.");
            Error(!(s.damping >= 0 && s.damping <= 1), "Damping must be between 0 and 1.");
            Error(s.iterationCount < 1 || s.maxIterationCount < 1 || s.maxIterationCount > AgesClothH.AGES_CLOTH_MAX_ITERATIONS,
                "iteration counts are out of range.");
            Error(s.subdivisionCount < 1 || s.subdivisionCount > AgesClothH.AGES_CLOTH_MAX_SUBSTEPS, "the substep count is out of range.");
            Error(!(s.solverFrequency >= 1), "the solver frequency must be at least 1 Hz.");
            return issues;
        }

        public static List<AgesIssue> Check(AgesClothShape s)
        {
            var issues = new List<AgesIssue>();
            if (!s) return issues;
            void Error(string m) => issues.Add(AgesIssue.Error($"{s.name}: {m}", s));
            switch (s.type)
            {
                case ClothShapeType.Sphere:
                case ClothShapeType.Capsule:
                    if (!(s.radius > 0)) Error("the radius must be above 0.");
                    break;
                case ClothShapeType.TaperedCapsule:
                    if (!(s.radius > 0) || !(s.endRadius > 0)) Error("both radii must be above 0.");
                    break;
                case ClothShapeType.Box:
                    if (!(s.halfExtents.x > 0 && s.halfExtents.y > 0 && s.halfExtents.z > 0)) Error("the box has no volume.");
                    break;
                case ClothShapeType.Convex:
                    if (!s.convexMesh) Error("assign a convex mesh.");
                    else if (!ClothHull.TryBuild(s.convexMesh, Vector3.one, out _))
                        Error("no convex hull can be made from this mesh (it needs to be readable and have volume).");
                    break;
            }
            return issues;
        }

        public static List<AgesIssue> Check(AgesClothAnchor pin)
        {
            var issues = new List<AgesIssue>();
            if (!pin) return issues;
            var cloth = pin.cloth ? pin.cloth : pin.GetComponentInParent<AgesCloth>();
            if (!cloth)
            {
                issues.Add(AgesIssue.Error("The pin has no cloth to hold: pick one, or put the pin under the cloth.", pin)
                    .WithAssignFromScene<AgesCloth>(pin, "cloth"));
                return issues;
            }
            if (!cloth.asset || cloth.asset.lods.Count == 0) return issues;   // the cloth reports its own asset problems
            var lod = cloth.asset.lods[Mathf.Clamp(cloth.lod, 0, cloth.asset.lods.Count - 1)];
            if (pin.particle >= lod.VertexCount)
                issues.Add(AgesIssue.Error($"Particle {pin.particle} does not exist: the cloth has {lod.VertexCount}. Use -1 to pick the nearest.", pin).At("particle")
                    .WithFix("Pick the nearest", () => AgesUndo.Modify(pin, "Pick Nearest Particle", () => pin.particle = -1)));
            else if (pin.particle < 0 && pin.searchRadius > 0 && cloth.FindNearestParticle(pin.transform.position, pin.searchRadius) < 0)
                issues.Add(AgesIssue.Warning("No cloth particle is within the search radius of this object, so the pin will hold nothing: move it onto the cloth or raise the radius.", pin).At("searchRadius"));
            return issues;
        }

        public static List<AgesIssue> Check(AgesCloth cloth)
        {
            var issues = new List<AgesIssue>();
            if (!cloth) return issues;
            if (!cloth.asset) issues.Add(AgesIssue.Error("Assign a cloth asset.", cloth).WithFix("Build cloth asset", () =>
            {
                var path = AgesPaths.Unique(AgesPaths.ForObject(cloth, "Cloth"), cloth.name + "Cloth");
                var built = CreateClothAssetWindow.Create(cloth.Renderer, ClothBuildOptions.Default, ClothPreset.Default, path);
                AgesUndo.Modify(cloth, "Assign cloth asset", () => cloth.asset = built);
            }));
            else
            {
                issues.AddRange(Check(cloth.asset));
                var smr = cloth.Renderer;
                if (smr.sharedMesh && cloth.asset.sourceMesh && smr.sharedMesh != cloth.asset.sourceMesh)
                    issues.Add(AgesIssue.Warning("The renderer's mesh is not the one this asset was made from: assign the matching mesh to the renderer, or build the cloth asset again from this renderer.", cloth));
                var names = new HashSet<string>(smr.bones.Where(b => b).Select(b => b.name));
                var missing = smr.bones.Length == 0 ? null : cloth.asset.boneNames.FirstOrDefault(n => !names.Contains(n));
                if (missing != null) issues.Add(AgesIssue.Error($"The skeleton has no bone named '{missing}': use the skeleton the cloth asset was built for, or build the asset again.", cloth));
            }
            if (cloth.settings) issues.AddRange(Check(cloth.settings));
            foreach (var s in cloth.shapes)
                if (s) issues.AddRange(Check(s));
            if (!string.IsNullOrEmpty(cloth.Error)) issues.Add(AgesIssue.Error(cloth.Error, cloth));
            return issues;
        }

        /// <summary>Checks every cloth asset in the project and every settings preset. Logs AGES-PASS/FAIL.</summary>
        [MenuItem("Tools/AGES/Cloth/Validate All Cloth Assets")]
        public static bool RunAll()
        {
            var assets = AssetDatabase.FindAssets("t:AgesClothAsset")
                .Select(g => AssetDatabase.LoadAssetAtPath<AgesClothAsset>(AssetDatabase.GUIDToAssetPath(g)));
            return RunAll(assets);
        }

        public static bool RunAll(IEnumerable<AgesClothAsset> assets)
        {
            bool ok = true;
            foreach (var asset in assets) ok &= Report("validate.asset " + asset.name, Check(asset));
            foreach (ClothPreset preset in Enum.GetValues(typeof(ClothPreset)))
            {
                var settings = ClothPresets.Create(preset);
                ok &= Report("validate.preset " + preset, Check(settings));
                UnityEngine.Object.DestroyImmediate(settings);
            }
            return ok;
        }

        static bool Report(string name, List<AgesIssue> issues)
        {
            bool ok = issues.All(i => i.Severity != AgesSeverity.Error);
            foreach (var i in issues) Debug.Log($"  {i.Severity}: {i.Message}");
            Debug.Log((ok ? "AGES-PASS " : "AGES-FAIL ") + name);
            return ok;
        }
    }
}
