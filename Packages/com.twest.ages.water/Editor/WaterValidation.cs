// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Water.Editor
{
    /// <summary>The checks of DESIGN section 10, each with its fix where one exists.</summary>
    static class WaterValidation
    {
        const string FeatureType = "AgesWaterRendererFeature";

        public static IEnumerable<AgesIssue> Volume(AgesWaterVolume v)
        {
            if (v.points.Count < v.MinPoints)
            {
                yield return AgesIssue.Error($"'{v.name}' needs at least {v.MinPoints} points.", v)
                    .WithFix("Add points", () => AgesUndo.Modify(v, "Add water points", () => { v.ResetShape(); v.MarkDirty(); }));
                yield break;
            }
            if (v is AgesRiver)
            {
                if (v.points.Any(p => !(p.width > 0f) || !(p.depth > 0f)))
                    yield return AgesIssue.Error($"'{v.name}' has a river point with no width or no depth.", v).WithFix("Set defaults", () =>
                        AgesUndo.Modify(v, "Set river width and depth", () =>
                        {
                            for (int i = 0; i < v.points.Count; ++i)
                            {
                                var p = v.points[i];
                                if (!(p.width > 0f)) p.width = 8f;
                                if (!(p.depth > 0f)) p.depth = 2f;
                                v.points[i] = p;
                            }
                            v.MarkDirty();
                        }));
                else if (v.points.All(p => Mathf.Abs(p.velocity) < 1e-3f))
                    yield return AgesIssue.Warning($"'{v.name}' has no flow: its ripples and foam do not move along the river.", v).WithFix("Set flow to 2 m/s", () =>
                        AgesUndo.Modify(v, "Set river flow", () =>
                        {
                            for (int i = 0; i < v.points.Count; ++i)
                            {
                                var p = v.points[i];
                                p.velocity = 2f;
                                v.points[i] = p;
                            }
                            v.MarkDirty();
                        }));
            }
            else
            {
                if (SelfIntersects(v.points))
                    yield return AgesIssue.Error($"The outline of '{v.name}' crosses itself: drag its points in the Scene view until the lines no longer cross.", v);
                if (v.heightmap == null)
                {
                    var terrain = TerrainUnder(v);
                    if (terrain != null)
                        yield return AgesIssue.Warning($"'{v.name}' is over a terrain but has no height grid: waves do not fade at the shore.", v)
                            .WithFix("Bake from terrain", () => Bake(v, terrain));
                }
            }
            if (v.Waves != null)
                foreach (var issue in Waves(v.Waves))
                    yield return issue;
        }

        public static IEnumerable<AgesIssue> Waves(AgesWaterWavesAsset a)
        {
            float sum = a.useExplicitWaves
                ? a.waves.Sum(w => w.steepness)
                : a.count * 0.5f * (a.smallSteepness + a.largeSteepness);
            if (sum <= 1f) yield break;
            // Waves rarely line up, so sums a little over 1 look fine.
            var message = $"The steepness of '{a.name}' adds up to {sum:0.##}: where wave crests meet, the surface can fold over itself.";
            yield return (sum > 8f ? AgesIssue.Warning(message, a) : AgesIssue.Info(message, a)).WithFix("Scale steepness", () =>
                AgesUndo.Modify(a, "Scale wave steepness", () =>
                {
                    float k = 1f / sum;
                    if (a.useExplicitWaves)
                        for (int i = 0; i < a.waves.Length; ++i) a.waves[i].steepness *= k;
                    else
                    {
                        a.smallSteepness *= k;
                        a.largeSteepness *= k;
                    }
                }));
        }

        public static IEnumerable<AgesIssue> Floater(AgesBuoyancy b)
        {
            var go = b.gameObject;
            bool agesBody = WaterBodyAdapters.Physics?.Invoke(go) != null;
            if (!agesBody)
            {
                if (!go.TryGetComponent<Rigidbody>(out var body))
                    yield return AgesIssue.Error($"'{b.name}' has no rigid body, so nothing can move it.", b)
                        .WithFix("Add Rigidbody", () => Undo.AddComponent<Rigidbody>(go));
                else if (body.isKinematic)
                    yield return AgesIssue.Error($"The Rigidbody of '{b.name}' is kinematic: water forces do nothing.", b)
                        .WithFix("Make dynamic", () => AgesUndo.Modify(body, "Make dynamic", () => body.isKinematic = false));
            }

            if (b.mode == BuoyancyMode.BoxColliders)
            {
                if (!go.GetComponentsInChildren<BoxCollider>().Any(c => !c.isTrigger))
                    yield return AgesIssue.Error($"'{b.name}' has no solid Box Collider to float on.", b)
                        .WithFix("Add Box Collider", () => Undo.AddComponent<BoxCollider>(go));
                yield break;
            }
            if (b.pontoons == null || b.pontoons.Length == 0)
            {
                yield return AgesIssue.Error($"'{b.name}' has no pontoons.", b).WithFix("Add 4 pontoons", () => SpreadPontoons(b));
                yield break;
            }
            if (b.pontoons.Length > 1 && Unstable(b))
                yield return AgesIssue.Warning($"The pontoons of '{b.name}' are in a line or all on one side of the center of mass: it will tip over.", b)
                    .WithFix("Spread pontoons", () => SpreadPontoons(b));
        }

        static bool Unstable(AgesBuoyancy b)
        {
            var points = b.pontoons.Select(p => new Vector2(p.position.x, p.position.z)).ToArray();
            var centre = Vector2.zero;
            if (!b.Settings.centerOnCenterOfMass && b.TryGetComponent<Rigidbody>(out var body))
                centre = new Vector2(body.centerOfMass.x, body.centerOfMass.z);

            float spread = 0f; // largest distance from the line through two of them
            for (int i = 1; i < points.Length; ++i)
            {
                var axis = points[i] - points[0];
                if (axis.sqrMagnitude < 1e-6f) continue;
                axis.Normalize();
                foreach (var p in points)
                    spread = Mathf.Max(spread, Mathf.Abs(axis.x * (p.y - points[0].y) - axis.y * (p.x - points[0].x)));
                break;
            }
            bool oneSide = points.All(p => p.x > centre.x) || points.All(p => p.x < centre.x) ||
                           points.All(p => p.y > centre.y) || points.All(p => p.y < centre.y);
            return spread < 0.01f || oneSide;
        }

        public static void SpreadPontoons(AgesBuoyancy b)
        {
            var half = new Vector3(0.5f, 0f, 0.5f);
            if (b.TryGetComponent<BoxCollider>(out var box))
            {
                var size = Vector3.Scale(box.size, b.transform.lossyScale);
                half = new Vector3(Mathf.Abs(size.x) * 0.5f, 0f, Mathf.Abs(size.z) * 0.5f);
            }
            float radius = Mathf.Max(Mathf.Min(half.x, half.z) * 0.8f, 0.05f);
            AgesUndo.Modify(b, "Spread pontoons", () => { b.pontoons = AgesBuoyancy.FourPontoons(half * 0.8f, radius); b.MarkDirty(); });
        }

        static bool SelfIntersects(List<WaterPoint> points)
        {
            int n = points.Count;
            for (int i = 0; i < n; ++i)
                for (int j = i + 2; j < n; ++j)
                {
                    if (i == 0 && j == n - 1) continue; // neighbours across the closing edge
                    if (Cross(points[i].position, points[(i + 1) % n].position, points[j].position, points[(j + 1) % n].position))
                        return true;
                }
            return false;
        }

        // Segments ab and cd cross, seen from above.
        static bool Cross(Vector3 a, Vector3 b, Vector3 c, Vector3 d)
        {
            float Side(Vector3 p, Vector3 q, Vector3 r) => (q.x - p.x) * (r.z - p.z) - (q.z - p.z) * (r.x - p.x);
            return Side(a, b, c) * Side(a, b, d) < 0f && Side(c, d, a) * Side(c, d, b) < 0f;
        }

        static Terrain TerrainUnder(AgesWaterVolume v)
        {
            var bounds = new Bounds(v.transform.TransformPoint(v.points[0].position), Vector3.zero);
            foreach (var p in v.points) bounds.Encapsulate(v.transform.TransformPoint(p.position));
            foreach (var terrain in Terrain.activeTerrains)
            {
                var origin = terrain.transform.position;
                var size = terrain.terrainData != null ? terrain.terrainData.size : Vector3.zero;
                if (bounds.max.x >= origin.x && bounds.min.x <= origin.x + size.x &&
                    bounds.max.z >= origin.z && bounds.min.z <= origin.z + size.z)
                    return terrain;
            }
            return null;
        }

        static void Bake(AgesWaterVolume v, Terrain terrain)
        {
            var map = ScriptableObject.CreateInstance<AgesWaterHeightmap>();
            map.Bake(terrain, 1f);
            AssetDatabase.CreateAsset(map, Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.ForObject(v, "Water"), $"{terrain.name}WaterHeightmap"));
            AssetDatabase.SaveAssetIfDirty(map);
            AgesUndo.Modify(v, "Assign water heightmap", () => { v.heightmap = map; v.MarkDirty(); });
        }

        /// <summary>Project set-up the surface needs.</summary>
        public static IEnumerable<AgesIssue> Setup(Object context)
        {
            if (!WaterSystem.TryOpen())
                yield return AgesIssue.Error("The ages_water library is not usable: " + WaterSystem.Error, context);

            var urp = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (urp == null)
            {
                yield return AgesIssue.Error("The water surface needs the Universal Render Pipeline (Project Settings > Graphics).", context);
                yield break;
            }
            if (!urp.supportsCameraDepthTexture || !urp.supportsCameraOpaqueTexture)
                yield return AgesIssue.Warning("The URP asset has the depth or opaque texture off: the water has no depth fade or refraction.", urp)
                    .WithFix("Enable both", () => AgesUndo.Modify(urp, "Enable URP textures", () =>
                    {
                        urp.supportsCameraDepthTexture = true;
                        urp.supportsCameraOpaqueTexture = true;
                    }));

            var type = TypeCache.GetTypesDerivedFrom<ScriptableRendererFeature>().FirstOrDefault(t => t.Name == FeatureType);
            if (type == null) yield break; // no renderer feature in this version of the package
            var data = urp.rendererDataList.Length > 0 ? urp.rendererDataList[0] : null;
            if (data != null && !data.rendererFeatures.Any(f => f != null && f.GetType() == type))
                yield return AgesIssue.Error("The URP renderer has no AGES Water feature: no water is drawn.", data)
                    .WithFix("Add feature", () => AddFeature(data, type));
        }

        /// <summary>The checks for the component that draws the water.</summary>
        public static IEnumerable<AgesIssue> Surface(Object context)
        {
            var surface = Object.FindAnyObjectByType<AgesWaterSurface>();
            if (surface == null)
            {
                if (Object.FindAnyObjectByType<AgesWaterVolume>() != null)
                    yield return AgesIssue.Error("There is no Water Surface in the scene: the water is not drawn.", context)
                        .WithFix("Add one", () => WaterMenus.EnsureSurface());
                yield break;
            }
            if (!surface.autoArea && !(surface.areaHalfSize.x > 0f && surface.areaHalfSize.y > 0f))
                yield return AgesIssue.Error("The Water Surface area has no size.", surface)
                    .WithFix("Use the automatic area", () => AgesUndo.Modify(surface, "Automatic water area", () => surface.autoArea = true));
            if (surface.tileSize < 4f)
                yield return AgesIssue.Error("The tile size is too small: the water would need millions of tiles.", surface)
                    .WithFix("Set 24 m", () => AgesUndo.Modify(surface, "Tile size", () => surface.tileSize = 24f));
            foreach (var volume in Object.FindObjectsByType<AgesWaterVolume>())
                if (volume.materialProfile != null && !(volume.materialProfile is AgesWaterMaterialProfile))
                    yield return AgesIssue.Warning($"'{volume.name}' has a Material Profile that is not a Water Material Profile: it is ignored.", volume)
                        .WithFix("Clear it", () => AgesUndo.Modify(volume, "Clear material profile", () => volume.materialProfile = null));
        }

        static void AddFeature(ScriptableRendererData data, Type type)
        {
            var feature = (ScriptableRendererFeature)ScriptableObject.CreateInstance(type);
            feature.name = "AGES Water";
            AssetDatabase.AddObjectToAsset(feature, data);
            Undo.RegisterCreatedObjectUndo(feature, "Add water feature");
            var so = new SerializedObject(data);
            var features = so.FindProperty("m_RendererFeatures");
            features.arraySize++;
            features.GetArrayElementAtIndex(features.arraySize - 1).objectReferenceValue = feature;
            if (AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out _, out long id))
            {
                var map = so.FindProperty("m_RendererFeatureMap");
                map.arraySize++;
                map.GetArrayElementAtIndex(map.arraySize - 1).longValue = id;
            }
            so.ApplyModifiedProperties();
            AssetDatabase.SaveAssetIfDirty(data);
        }

        /// <summary>Everything wrong with the open scenes.</summary>
        public static List<AgesIssue> All()
        {
            var issues = new List<AgesIssue>(Setup(null));
            foreach (var v in Object.FindObjectsByType<AgesWaterVolume>()) issues.AddRange(Volume(v));
            foreach (var b in Object.FindObjectsByType<AgesBuoyancy>()) issues.AddRange(Floater(b));
            if (Object.FindObjectsByType<AgesWaterManager>().Length == 0)
                issues.Add(AgesIssue.Error("There is no Water Manager in the scene: nothing floats.")
                    .WithFix("Add one", () => WaterMenus.EnsureManager()));
            else
                issues.AddRange(Surface(null));
            return issues;
        }

        [MenuItem("Tools/AGES/Water/Validate All")]
        static void ValidateAll()
        {
            var issues = All();
            foreach (var i in issues)
            {
                if (i.Severity == AgesSeverity.Error) Debug.LogError("[ages:water] " + i.Message, i.Context);
                else if (i.Severity == AgesSeverity.Warning) Debug.LogWarning("[ages:water] " + i.Message, i.Context);
                else Debug.Log("[ages:water] " + i.Message, i.Context);
            }
            Debug.Log($"[ages:water] validation: {issues.Count} issue(s)");
        }
    }
}
