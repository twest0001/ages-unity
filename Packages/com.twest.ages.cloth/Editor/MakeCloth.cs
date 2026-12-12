// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using Unity.Collections;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Cloth.EditorTools
{
    /// <summary>What Make Cloth does with an ordinary mesh.</summary>
    [Serializable]
    public struct MakeClothOptions
    {
        /// <summary>Pin the vertices along the top edge.</summary>
        public bool pinTop;
        /// <summary>Height of the pinned top band as a fraction of the object's height (at least one row of vertices is always pinned).</summary>
        public float pinBand;
        /// <summary>Also pin vertices that touch or sit very near other geometry (poles, arches, rails).</summary>
        public bool pinNearGeometry;
        /// <summary>How close counts as touching, in meters.</summary>
        public float nearDistance;
        /// <summary>Add collision shapes fitted to nearby geometry (columns, walls, arches) so wind cannot push the cloth through them.</summary>
        public bool autoColliders;
        /// <summary>How far around the cloth's bounds geometry becomes a collider, in meters.</summary>
        public float colliderMargin;
        /// <summary>Pick the settings preset from the size (curtain, banner or flag).</summary>
        public bool autoPreset;
        /// <summary>The preset when autoPreset is off.</summary>
        public ClothPreset preset;
        /// <summary>Add an AgesClothWind to the scene when it has none (aligned with the wind system when it is installed).</summary>
        public bool hookWind;
        /// <summary>Vertices closer than this are welded for the simulation, in millimeters.</summary>
        public float weldMillimetres;
        /// <summary>Simulate the full render mesh instead of a reduced simulation mesh (slow for finely modelled pieces).</summary>
        public bool fullResolution;
        /// <summary>Keep single-sided materials single-sided. Off (the default): cloth is drawn from both sides, through a cloth-owned material copy with culling off.</summary>
        public bool singleSided;
        /// <summary>Most simulation vertices one piece gets (0 = ClothDecimator.DefaultMaxVertices). Smaller pieces get fewer.</summary>
        public int maxSimVertices;

        public static MakeClothOptions Default => new MakeClothOptions
        {
            pinTop = true, pinBand = 0.03f, pinNearGeometry = true, nearDistance = 0.04f,
            autoColliders = true, colliderMargin = 0.3f, autoPreset = true, preset = ClothPreset.Curtain, hookWind = true, weldMillimetres = 1f,
        };
    }

    /// <summary>What Make Cloth made for one object.</summary>
    public sealed class MakeClothResult
    {
        public GameObject source;
        public GameObject clothObject;
        public AgesCloth cloth;
        public AgesClothAsset asset;
        public ClothPreset preset;
        public int vertices, pinned, nearPinned, colliders;
        /// <summary>Vertices of the render mesh the simulation mesh stands in for.</summary>
        public int renderVertices;
        public bool attachmentLine;
        public Vector3 size;
        public string error;
        public bool Ok => error == null;
    }

    /// <summary>
    /// One-click cloth from ordinary MeshFilter/MeshRenderer objects. The original renderer is only
    /// switched off: the cloth lives on a child object with a skinned renderer that has the same
    /// mesh and materials, so Revert is exact and prefab instances stay intact.
    /// </summary>
    public static class MakeCloth
    {
        public const string UndoName = "Make Cloth";
        static readonly Regex s_FabricName = new Regex("curtain|fabric|cloth|banner|flag|drape|tapestry|canopy|awning|sail|cape",
            RegexOptions.IgnoreCase | RegexOptions.Compiled);

        static readonly Regex s_NotFabric = new Regex("pole|rod|rail|bracket|hook|stick|ring|holder|stand|mast",
            RegexOptions.IgnoreCase | RegexOptions.Compiled);

        /// <summary>True for an object with a mesh renderer and mesh that is not cloth yet.</summary>
        public static bool CanMake(GameObject go)
        {
            if (!go) return false;
            var mf = go.GetComponent<MeshFilter>();
            return mf && mf.sharedMesh && go.GetComponent<MeshRenderer>() && !go.GetComponent<SkinnedMeshRenderer>()
                && !go.GetComponent<AgesCloth>() && !FindMade(go);
        }

        /// <summary>The cloth object Make Cloth created next to this object (or this object itself).</summary>
        public static AgesMadeCloth FindMade(GameObject go)
        {
            if (!go) return null;
            if (go.TryGetComponent<AgesMadeCloth>(out var self)) return self;
            var mr = go.GetComponent<MeshRenderer>();
            if (!mr) return null;
            foreach (var made in go.GetComponentsInChildren<AgesMadeCloth>(true))
                if (made.original == mr) return made;
            return null;
        }

        /// <summary>The objects of a selection that can be made into cloth.</summary>
        public static List<GameObject> Targets(IEnumerable<GameObject> selection)
        {
            var result = new List<GameObject>();
            if (selection == null) return result;
            foreach (var go in selection)
                if (CanMake(go) && !result.Contains(go)) result.Add(go);
            return result;
        }

        /// <summary>Mesh objects in the open scenes whose name or material name looks like fabric.</summary>
        public static List<GameObject> FindFabrics()
        {
            var result = new List<GameObject>();
            foreach (var mr in Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Exclude))
            {
                if (!CanMake(mr.gameObject) || s_NotFabric.IsMatch(mr.name)) continue;
                bool match = s_FabricName.IsMatch(mr.name);
                foreach (var m in mr.sharedMaterials)
                    match |= m && s_FabricName.IsMatch(m.name);
                if (match) result.Add(mr.gameObject);
            }
            result.Sort((a, b) => string.CompareOrdinal(a.name, b.name));
            return result;
        }

        /// <summary>
        /// Makes every target into cloth with one Undo step. <paramref name="progress"/> gets the
        /// fraction and a message and returns true to cancel (null = no progress bar).
        /// </summary>
        public static List<MakeClothResult> MakeAll(IReadOnlyList<GameObject> targets, MakeClothOptions options,
            Func<float, string, bool> progress = null)
        {
            var results = new List<MakeClothResult>();
            if (targets == null || targets.Count == 0) return results;
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName(UndoName);

            var selected = new HashSet<GameObject>(targets);
            var scene = new SceneGeometry(selected);
            scene.Colliders = options.autoColliders ? new ColliderSet() : null;
            for (int i = 0; i < targets.Count; i++)
            {
                if (progress != null && progress(i / (float)targets.Count, $"{targets[i].name} ({i + 1} of {targets.Count})"))
                    break;
                MakeClothResult r;
                try
                {
                    r = Make(targets[i], options, scene);
                }
                catch (Exception e) when (e is ArgumentException || e is InvalidOperationException)
                {
                    r = new MakeClothResult { source = targets[i], error = e.Message };
                }
                results.Add(r);
            }
            if (options.hookWind && results.Exists(r => r.Ok)) HookWind(results.FindAll(r => r.Ok));
            Undo.CollapseUndoOperations(group);
            foreach (var r in results)
                if (!r.Ok) Debug.LogWarning($"[ages] Make Cloth skipped '{(r.source ? r.source.name : "?")}': {r.error}", r.source);
            return results;
        }

        /// <summary>Makes one object into cloth (no progress bar and no Undo grouping; see MakeAll).</summary>
        public static MakeClothResult Make(GameObject source, MakeClothOptions options, SceneGeometry geometry = null)
        {
            if (!CanMake(source)) throw new ArgumentException($"'{(source ? source.name : "?")}' has no mesh renderer to turn into cloth, or already is cloth");
            var mr = source.GetComponent<MeshRenderer>();
            var mesh = source.GetComponent<MeshFilter>().sharedMesh;
            var materials = mr.sharedMaterials;
            var submeshes = ChooseSubmeshes(mesh, materials);

            // The cloth object: same mesh and materials, one bone (itself), so the mesh keeps its place.
            var go = new GameObject(source.name + " Cloth") { layer = source.layer };
            Undo.RegisterCreatedObjectUndo(go, UndoName);
            go.transform.SetParent(source.transform, false);
            var skinned = Object.Instantiate(mesh);
            skinned.name = mesh.name + " (cloth)";
            skinned.bindposes = new[] { Matrix4x4.identity };
            var perVertex = new NativeArray<byte>(skinned.vertexCount, Allocator.Temp);
            var weights = new NativeArray<BoneWeight1>(skinned.vertexCount, Allocator.Temp);
            for (int i = 0; i < weights.Length; i++)
            {
                perVertex[i] = 1;
                weights[i] = new BoneWeight1 { boneIndex = 0, weight = 1 };
            }
            skinned.SetBoneWeights(perVertex, weights);
            perVertex.Dispose();
            weights.Dispose();

            var smr = go.AddComponent<SkinnedMeshRenderer>();
            smr.sharedMesh = skinned;
            smr.bones = new[] { go.transform };
            smr.rootBone = go.transform;
            smr.sharedMaterials = options.singleSided ? materials : TwoSided(materials, source);
            smr.shadowCastingMode = mr.shadowCastingMode;
            smr.receiveShadows = mr.receiveShadows;
            smr.lightProbeUsage = mr.lightProbeUsage;
            smr.reflectionProbeUsage = mr.reflectionProbeUsage;
            smr.renderingLayerMask = mr.renderingLayerMask;
            smr.motionVectorGenerationMode = mr.motionVectorGenerationMode;
            smr.updateWhenOffscreen = true;

            // World-space shape of the cloth part, for the presets and the pins.
            var matrix = go.transform.localToWorldMatrix;
            var bounds = WorldBounds(mesh, submeshes, matrix);
            float height = bounds.size.y, width = Mathf.Max(bounds.size.x, bounds.size.z);
            var preset = options.autoPreset ? PickPreset(height, width) : options.preset;
            float scale = Mathf.Max(1e-6f, go.transform.lossyScale.magnitude / Mathf.Sqrt(3));

            var build = ClothBuildOptions.Default;
            build.submeshes = submeshes;
            build.weldTolerance = Mathf.Max(0.0001f, options.weldMillimetres) * 0.001f / scale;
            build.pin = ClothPinMode.None;
            var asset = ScriptableObject.CreateInstance<AgesClothAsset>();
            Mesh simMesh = null;
            int budget = 0;
            if (!options.fullResolution)
            {
                budget = SimBudget(mesh, submeshes, build.weldTolerance, options, scale);
                simMesh = ClothDecimator.Decimate(mesh, submeshes, budget, build.weldTolerance);
                build.simMesh = simMesh;
            }
            try { ClothBuilder.Build(asset, smr, build); }
            finally { if (simMesh) Object.DestroyImmediate(simMesh); }

            var result = new MakeClothResult
            {
                source = source, clothObject = go, asset = asset, preset = preset,
                size = bounds.size, vertices = asset.lods[0].positions.Length, renderVertices = asset.render.VertexCount,
            };
            // The render mesh sits a little off the coarser simulation surface (trim, hems, the other layer): the cloth
            // keeps that much further from colliders, so the drawn vertices stay out of them too.
            float offset = RenderOffset(asset.lods[0], asset.render, scale);
            float thickness = Mathf.Min(MaxThickness, offset + 0.035f);
            var skip = new HashSet<GameObject> { source, go };
            var near = options.pinNearGeometry ? (geometry ?? new SceneGeometry(skip)).Triangles(bounds, options.nearDistance) : null;
            for (int l = 0; l < asset.lods.Count; l++)
            {
                Pins(asset.lods[l], matrix, scale, bounds, options, near, preset, thickness, out int top, out int nearCount, out bool attachment);
                if (l == 0)
                {
                    result.pinned = top + nearCount;
                    result.nearPinned = nearCount;
                    result.attachmentLine = attachment;
                }
            }

            string path = ReusablePath(AgesPaths.ForObject(source, "Cloth"), source.name + "Cloth", go);
            asset.name = Path.GetFileNameWithoutExtension(path);
            var settings = ClothPresets.Create(preset);
            settings.collisionThickness = Mathf.Max(settings.collisionThickness, thickness);
            // Keep the step small whatever the frame rate: a slow editor frame must not tear thin trim and hems.
            settings.dynamicSubstepDeltaTime = 1f / 60f;
            settings.maxIterationCount = Mathf.Max(settings.maxIterationCount, 8);
            // Thin trim strips and hems crumple in gusts when bending is nearly free: a floor keeps edges straight.
            // Four iterations keep a curtain's edges within a few percent in a gale (ClothQualityTests); each one costs every frame.
            settings.iterationCount = Mathf.Max(settings.iterationCount, 4);
            if (settings.bendingStiffness.low < 0.6f) settings.bendingStiffness = new ClothWeighted(0.6f);
            asset.defaultSettings = settings;
            AssetDatabase.CreateAsset(asset, path);
            AssetDatabase.AddObjectToAsset(settings, asset);
            AssetDatabase.AddObjectToAsset(skinned, asset);
            asset.Cook();
            EditorUtility.SetDirty(asset);
            AssetDatabase.SaveAssetIfDirty(asset);

            var cloth = Undo.AddComponent<AgesCloth>(go);
            cloth.asset = asset;
            cloth.worldCollision = 0;
            cloth.updateWhenOffscreen = false; // no camera sees it: no simulation (it picks up where it was)
            if (options.autoColliders && geometry != null && geometry.Colliders != null)
            {
                // Colliders reach as far as the cloth can move from its rest shape, not just around where it hangs.
                var free = FreeVertices(asset.lods[0], matrix, scale, out var freeReach);
                float reach = 0;
                foreach (float r in freeReach) reach = Mathf.Max(reach, r);
                result.colliders = geometry.Colliders.Add(cloth, bounds, reach + options.colliderMargin, options.colliderMargin, settings.collisionThickness, geometry, free, freeReach);
            }
            ClothPresets.Apply(cloth, preset);
            var made = Undo.AddComponent<AgesMadeCloth>(go);
            made.original = mr;
            made.pinRule = options.pinNearGeometry ? 1 : 0;
            Undo.RecordObject(mr, UndoName);
            mr.enabled = false;
            EditorUtility.SetDirty(mr);
            result.cloth = cloth;
            if (PrefabUtility.IsPartOfPrefabInstance(mr)) PrefabUtility.RecordPrefabInstancePropertyModifications(mr);
            return result;
        }

        /// <summary>
        /// The asset path for a piece's cloth data. Making the same piece again (rebuilding a scene) replaces the data
        /// of the last run instead of piling up "Name 1.asset", "Name 2.asset" copies; data some other cloth in a loaded
        /// scene still uses is never replaced, that piece gets a new numbered file.
        /// </summary>
        static string ReusablePath(string folder, string name, GameObject made)
        {
            AgesPaths.Ensure(folder);
            string path = AgesPaths.Unique(folder, name);
            string plain = $"{folder}/{name}.asset";
            if (path == plain) return path;
            var old = AssetDatabase.LoadAssetAtPath<AgesClothAsset>(plain);
            if (!old) return path;
            foreach (var user in Object.FindObjectsByType<AgesCloth>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (user.asset == old && user.gameObject != made) return path;
            return AssetDatabase.DeleteAsset(plain) ? plain : path;
        }

        static readonly Dictionary<Material, Material> s_TwoSided = new Dictionary<Material, Material>();

        /// <summary>
        /// Materials that draw both sides: a single-sided material (render face Front) gets a copy with culling off, saved
        /// next to the cloth data and shared by every piece that uses the same material. Others are kept.
        /// </summary>
        public static Material[] TwoSided(Material[] materials, GameObject source)
        {
            var result = new Material[materials.Length];
            for (int i = 0; i < materials.Length; i++)
            {
                var m = materials[i];
                result[i] = m;
                if (!m || !m.HasProperty("_Cull") || Mathf.RoundToInt(m.GetFloat("_Cull")) != (int)CullMode.Back) continue;
                if (!s_TwoSided.TryGetValue(m, out var copy) || !copy)
                {
                    string folder = AgesPaths.ForObject(source, "Cloth");
                    string baseName = string.IsNullOrWhiteSpace(m.name) ? "Cloth Material" : m.name.Trim();
                    string existing = $"{folder}/{baseName} Two Sided.mat";
                    copy = AssetDatabase.LoadAssetAtPath<Material>(existing);
                    if (!copy || copy.shader != m.shader)
                    {
                        copy = new Material(m) { name = baseName + " Two Sided" };
                        AssetDatabase.CreateAsset(copy, AgesPaths.Unique(folder, baseName + " Two Sided", "mat"));
                    }
                    copy.CopyPropertiesFromMaterial(m);
                    copy.SetFloat("_Cull", (float)CullMode.Off);
                    EditorUtility.SetDirty(copy);
                    s_TwoSided[m] = copy;
                }
                result[i] = copy;
            }
            return result;
        }

        /// <summary>Simulation vertices one piece gets: about one per 12 cm of surface, at most the option's maximum.</summary>
        public static int SimBudget(Mesh mesh, int[] submeshes, float weld, MakeClothOptions options, float scale)
        {
            ClothDecimator.Measure(mesh, submeshes, weld, out _, out float area);
            return ClothDecimator.Budget(area * scale * scale, options.maxSimVertices > 0 ? options.maxSimVertices : ClothDecimator.DefaultMaxVertices);
        }

        /// <summary>The simulation vertices a piece would get (and how many its mesh has), for showing the budget before making cloth.</summary>
        public static (int simulated, int mesh) Estimate(GameObject go, MakeClothOptions options)
        {
            var mf = go ? go.GetComponent<MeshFilter>() : null;
            if (!mf || !mf.sharedMesh) return (0, 0);
            var mesh = mf.sharedMesh;
            var submeshes = ChooseSubmeshes(mesh, go.GetComponent<MeshRenderer>() ? go.GetComponent<MeshRenderer>().sharedMaterials : null);
            float scale = Mathf.Max(1e-6f, go.transform.lossyScale.magnitude / Mathf.Sqrt(3));
            float weld = Mathf.Max(0.0001f, options.weldMillimetres) * 0.001f / scale;
            ClothDecimator.Measure(mesh, submeshes, weld, out int vertices, out _);
            if (options.fullResolution) return (vertices, vertices);
            return (Mathf.Min(vertices, SimBudget(mesh, submeshes, weld, options, scale)), vertices);
        }

        /// <summary>Puts back the original mesh renderer and removes the cloth object (one Undo step).</summary>
        public static int Revert(IEnumerable<GameObject> objects)
        {
            var found = new List<AgesMadeCloth>();
            foreach (var go in objects)
            {
                var made = FindMade(go);
                if (made && !found.Contains(made)) found.Add(made);
            }
            if (found.Count == 0) return 0;
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName("Revert Cloth To Static Mesh");
            foreach (var made in found)
            {
                if (made.original)
                {
                    Undo.RecordObject(made.original, "Revert Cloth To Static Mesh");
                    made.original.enabled = true;
                    EditorUtility.SetDirty(made.original);
                    if (PrefabUtility.IsPartOfPrefabInstance(made.original))
                        PrefabUtility.RecordPrefabInstancePropertyModifications(made.original);
                }
                Undo.DestroyObjectImmediate(made.gameObject);
            }
            ColliderSet.Cleanup();
            Undo.CollapseUndoOperations(group);
            return found.Count;
        }

        /// <summary>Submeshes of the mesh that are the fabric: by material name, else all of them.</summary>
        public static int[] ChooseSubmeshes(Mesh mesh, Material[] materials)
        {
            if (mesh.subMeshCount <= 1) return null;
            var picked = new List<int>();
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                var m = materials != null && materials.Length > 0 ? materials[Mathf.Min(s, materials.Length - 1)] : null;
                if (m && s_FabricName.IsMatch(m.name)) picked.Add(s);
            }
            return picked.Count > 0 && picked.Count < mesh.subMeshCount ? picked.ToArray() : null;
        }

        /// <summary>Curtain, banner or flag from the world height and the larger horizontal size.</summary>
        public static ClothPreset PickPreset(float height, float width)
        {
            if (height >= 0.8f && height / Mathf.Max(1e-3f, width) >= 2.5f) return ClothPreset.Banner;
            if (height >= 1.2f) return ClothPreset.Curtain;
            return ClothPreset.Flag;
        }

        static Bounds WorldBounds(Mesh mesh, int[] submeshes, Matrix4x4 matrix)
        {
            var vertices = mesh.vertices;
            var used = new HashSet<int>();
            for (int s = 0; s < mesh.subMeshCount; s++)
                if (submeshes == null || Array.IndexOf(submeshes, s) >= 0)
                    foreach (int i in mesh.GetIndices(s)) used.Add(i);
            bool first = true;
            var b = new Bounds();
            foreach (int i in used)
            {
                var p = matrix.MultiplyPoint3x4(vertices[i]);
                if (first) b = new Bounds(p, Vector3.zero);
                else b.Encapsulate(p);
                first = false;
            }
            return b;
        }

        /// <summary>
        /// Fills the max distance map: 0 for pinned vertices (top band, and vertices near other
        /// geometry), growing with the distance from the nearest pin for the rest.
        /// </summary>
        static void Pins(ClothSimLod lod, Matrix4x4 matrix, float scale, Bounds bounds, MakeClothOptions o,
            List<Vector3[]> near, ClothPreset preset, float thickness, out int topCount, out int nearCount, out bool attachment)
        {
            int n = lod.positions.Length;
            var world = new Vector3[n];
            for (int i = 0; i < n; i++) world[i] = matrix.MultiplyPoint3x4(lod.positions[i]);
            float low = bounds.min.y, height = Mathf.Max(1e-4f, bounds.size.y);
            float horizontal = Mathf.Max(bounds.size.x, bounds.size.z);
            bool flat = height < 0.05f * horizontal; // lies down: no top edge to hang from

            float spacing = TypicalEdge(lod, world);
            float band = Mathf.Min(0.35f * height, Mathf.Max(o.pinBand * height, 1.5f * spacing));
            var pinned = new bool[n];
            topCount = nearCount = 0;
            // Vertices touching or very near other geometry (the attachment line), upper part only.
            var hits = new List<int>();
            if (near != null && near.Count > 0)
            {
                float limit = o.nearDistance * o.nearDistance;
                for (int i = 0; i < n; i++)
                {
                    if (world[i].y < low + 0.4f * height) continue; // only the upper part hangs from something
                    foreach (var t in near)
                        if (DistanceSqr(world[i], t[0], t[1], t[2]) <= limit)
                        {
                            hits.Add(i);
                            break;
                        }
                }
            }
            // A long contact line (a swag along an arch or rail) is the attachment itself: pin only
            // that line, not the top band, so the rest can sway.
            // Tall hanging pieces (curtains) always keep the full top edge; only wide, shallow pieces whose
            // contact line spans most of their width (swags, round fabrics) use the line alone.
            bool tall = height >= 0.8f * horizontal;
            attachment = false;
            if (!tall && hits.Count >= Mathf.Max(6, 0.04f * n))
            {
                var span = new Bounds(world[hits[0]], Vector3.zero);
                foreach (int i in hits) span.Encapsulate(world[i]);
                attachment = Mathf.Max(span.size.x, span.size.z) >= 0.6f * horizontal;
            }
            if (o.pinTop && !flat && !attachment)
                for (int i = 0; i < n; i++)
                    if (world[i].y >= bounds.max.y - band)
                    {
                        pinned[i] = true;
                        topCount++;
                    }
            // Hugging a wall must not freeze the whole piece: then keep only the top third.
            bool tooMany = hits.Count + topCount > 0.4f * n;
            foreach (int i in hits)
            {
                if (pinned[i]) continue;
                if (tooMany && world[i].y < bounds.max.y - 0.3f * height) continue;
                pinned[i] = true;
                nearCount++;
            }

            float free = Mathf.Clamp((preset == ClothPreset.Banner ? 0.3f : 0.35f) * height, 0.15f, 1.5f) / scale;
            float ramp = Mathf.Max(0.35f * height, 1e-3f);
            var pins = new List<Vector3>();
            for (int i = 0; i < n; i++)
                if (pinned[i]) pins.Add(world[i]);
            var values = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
            for (int i = 0; i < n; i++)
            {
                if (pinned[i])
                {
                    values[i] = 0;
                    continue;
                }
                float d = float.MaxValue;
                foreach (var p in pins) d = Mathf.Min(d, (p - world[i]).sqrMagnitude);
                d = pins.Count == 0 ? ramp : Mathf.Sqrt(d);
                values[i] = Mathf.Max(Mathf.Max(0.02f, thickness + 0.01f) / scale, Mathf.Clamp01(d / ramp) * free);
            }
        }

        const float MaxThickness = 0.06f;

        /// <summary>
        /// How far render vertices sit from the simulation surface they follow (99th percentile, world meters).
        /// A coarse simulation mesh is a rough stand-in for the drawn one; this is the gap collisions have to allow.
        /// </summary>
        static float RenderOffset(ClothSimLod lod, ClothRenderData render, float scale)
        {
            var pos = render.positions;
            var tris = lod.triangles;
            if (pos == null || pos.Length == 0 || tris.Length < 3) return 0;
            int step = Mathf.Max(1, pos.Length / 1500);
            var distances = new List<float>();
            for (int i = 0; i < pos.Length; i += step)
            {
                float best = float.MaxValue;
                for (int t = 0; t + 2 < tris.Length; t += 3)
                    best = Mathf.Min(best, DistanceSqr(pos[i], lod.positions[tris[t]], lod.positions[tris[t + 1]], lod.positions[tris[t + 2]]));
                distances.Add(Mathf.Sqrt(best));
            }
            distances.Sort();
            return distances[Mathf.Min(distances.Count - 1, Mathf.FloorToInt(distances.Count * 0.99f))] * scale;
        }

        /// <summary>World positions of the vertices that can move, and how far each can go from there.</summary>
        static List<Vector3> FreeVertices(ClothSimLod lod, Matrix4x4 matrix, float scale, out List<float> reach)
        {
            var max = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
            var result = new List<Vector3>();
            reach = new List<float>();
            for (int i = 0; i < lod.positions.Length; i++)
                if (max[i] > 0)
                {
                    result.Add(matrix.MultiplyPoint3x4(lod.positions[i]));
                    reach.Add(max[i] * scale);
                }
            return result;
        }

        static float TypicalEdge(ClothSimLod lod, Vector3[] world)
        {
            var lengths = new List<float>();
            var t = lod.triangles;
            int step = Mathf.Max(3, t.Length / 3 / 400 * 3);
            for (int i = 0; i + 2 < t.Length; i += step)
                lengths.Add((world[t[i]] - world[t[i + 1]]).magnitude);
            if (lengths.Count == 0) return 0.05f;
            lengths.Sort();
            return Mathf.Max(1e-3f, lengths[lengths.Count / 2]);
        }

        static float DistanceSqr(Vector3 p, Vector3 a, Vector3 b, Vector3 c) => (ClosestPointOnTriangle(p, a, b, c) - p).sqrMagnitude;

        /// <summary>Closest point of triangle abc to p.</summary>
        public static Vector3 ClosestPointOnTriangle(Vector3 p, Vector3 a, Vector3 b, Vector3 c)
        {
            var ab = b - a;
            var ac = c - a;
            var ap = p - a;
            float d1 = Vector3.Dot(ab, ap), d2 = Vector3.Dot(ac, ap);
            if (d1 <= 0 && d2 <= 0) return a;
            var bp = p - b;
            float d3 = Vector3.Dot(ab, bp), d4 = Vector3.Dot(ac, bp);
            if (d3 >= 0 && d4 <= d3) return b;
            float vc = d1 * d4 - d3 * d2;
            if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
            var cp = p - c;
            float d5 = Vector3.Dot(ab, cp), d6 = Vector3.Dot(ac, cp);
            if (d6 >= 0 && d5 <= d6) return c;
            float vb = d5 * d2 - d1 * d6;
            if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
            float va = d3 * d6 - d5 * d4;
            if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0)
                return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
            float denom = 1f / (va + vb + vc);
            return a + ab * (vb * denom) + ac * (vc * denom);
        }

        /// <summary>
        /// The other meshes of the open scenes (not the ones being converted, not moving bodies).
        /// Triangles that face up (floors) are left out: cloth should not be pinned to the ground.
        /// </summary>
        public sealed class SceneGeometry
        {
            /// <summary>Collision shapes made for this batch (null: none are made).</summary>
            public ColliderSet Colliders;
            readonly List<MeshRenderer> _renderers = new List<MeshRenderer>();
            readonly Dictionary<MeshRenderer, Vector3[]> _world = new Dictionary<MeshRenderer, Vector3[]>();

            public SceneGeometry(HashSet<GameObject> excluded)
            {
                foreach (var mr in Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Exclude))
                {
                    if (!mr.enabled || excluded.Contains(mr.gameObject) || mr.GetComponentInParent<AgesCloth>()) continue;
                    if (mr.GetComponentInParent<Rigidbody>() || !mr.TryGetComponent<MeshFilter>(out var mf) || !mf.sharedMesh) continue;
                    _renderers.Add(mr);
                }
            }

            /// <summary>World triangles within <paramref name="distance"/> of the bounds.</summary>
            public List<Vector3[]> Triangles(Bounds bounds, float distance, bool includeFloors = false)
            {
                var result = new List<Vector3[]>();
                bounds.Expand(distance * 2);
                foreach (var mr in _renderers)
                {
                    if (!mr.bounds.Intersects(bounds)) continue;
                    var mesh = mr.GetComponent<MeshFilter>().sharedMesh;
                    if (!_world.TryGetValue(mr, out var v))
                    {
                        var local = mesh.vertices;
                        var m = mr.transform.localToWorldMatrix;
                        v = new Vector3[local.Length];
                        for (int i = 0; i < v.Length; i++) v[i] = m.MultiplyPoint3x4(local[i]);
                        _world[mr] = v;
                    }
                    for (int s = 0; s < mesh.subMeshCount; s++)
                    {
                        var ind = mesh.GetIndices(s);
                        if (mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                        for (int i = 0; i + 2 < ind.Length; i += 3)
                        {
                            Vector3 a = v[ind[i]], b = v[ind[i + 1]], c = v[ind[i + 2]];
                            var tb = new Bounds(a, Vector3.zero);
                            tb.Encapsulate(b);
                            tb.Encapsulate(c);
                            if (!tb.Intersects(bounds)) continue;
                            var normal = Vector3.Cross(b - a, c - a).normalized;
                            if (!includeFloors && normal.y > 0.7f) continue;
                            result.Add(new[] { a, b, c });
                        }
                    }
                }
                return result;
            }
        }

        /// <summary>
        /// Collision shapes fitted to the geometry around cloth: vertical round pieces (columns) become
        /// capsules, everything else thin oriented boxes lying on the surface in small pieces, so arches and
        /// curved walls are followed. Shapes are shared
        /// between cloths of one batch and live under one "Cloth Colliders" object.
        /// </summary>
        public sealed class ColliderSet
        {
            public const string ContainerName = "Cloth Colliders";
            const int MaxPerCloth = 256;
            GameObject _container;
            readonly Dictionary<string, AgesClothShape> _shapes = new Dictionary<string, AgesClothShape>();

            /// <summary>
            /// Fits and assigns shapes to the cloth; returns how many it uses. <paramref name="reach"/> is how far
            /// the cloth can move from its rest shape (its largest max distance) plus <paramref name="margin"/>: colliders
            /// are fitted that far out, and only those some vertex can actually reach are kept.
            /// <paramref name="thickness"/> is the collision thickness the cloth will use.
            /// </summary>
            public int Add(AgesCloth cloth, Bounds bounds, float reach, float margin, float thickness, SceneGeometry geometry, List<Vector3> freeVertices, List<float> freeReach)
            {
                var area = bounds;
                area.Expand((reach + thickness) * 2);
                var triangles = geometry.Triangles(area, 0f, includeFloors: true);
                var patches = Patches(triangles, area, out var members);
                var fitted = new List<(float distance, Func<AgesClothShape> make)>();
                var flat = new List<Vector3[]>();
                for (int p = 0; p < patches.Count; p++)
                {
                    var (clipped, whole) = patches[p];
                    if (IsColumn(clipped, whole))
                    {
                        if (!ColumnClear(clipped, whole, freeVertices, thickness)) continue;
                        var b = clipped;
                        var w = whole;
                        fitted.Add((bounds.SqrDistance(b.center), () => Column(b, w)));
                    }
                    else foreach (int t in members[p]) flat.Add(triangles[t]);
                }
                foreach (var slab in FitSlabs(flat, freeVertices, thickness))
                {
                    var s = slab;
                    if (!Reachable(s.Center, new Vector3((s.MaxU - s.MinU), (s.MaxV - s.MinV), (s.MaxN - s.MinN)).magnitude * 0.5f, freeVertices, freeReach, 0.1f + thickness)) continue;
                    fitted.Add((bounds.SqrDistance(s.Center), () => Box(s)));
                }
                fitted.Sort((a, b) => a.distance.CompareTo(b.distance));
                int count = 0;
                Undo.RecordObject(cloth, UndoName);
                foreach (var (_, make) in fitted)
                {
                    if (count >= MaxPerCloth) break;
                    var shape = make();
                    if (!cloth.shapes.Contains(shape)) cloth.shapes.Add(shape);
                    count++;
                }
                EditorUtility.SetDirty(cloth);
                return count;
            }

            // Some vertex can get within reach of the sphere around a collider.
            static bool Reachable(Vector3 center, float radius, List<Vector3> free, List<float> freeReach, float extra)
            {
                for (int i = 0; i < free.Count; i++)
                {
                    float limit = freeReach[i] + extra + radius;
                    if ((free[i] - center).sqrMagnitude <= limit * limit) return true;
                }
                return false;
            }

            /// <summary>A round column the rest pose already touches would shove the cloth around from the first frame: leave it out.</summary>
            static bool ColumnClear(Bounds b, Bounds whole, List<Vector3> free, float thickness)
            {
                float r = Mathf.Max(0.02f, (whole.extents.x + whole.extents.z) * 0.5f);
                var c = whole.center;
                float clearance = thickness + 0.005f;
                foreach (var v in free)
                    if (v.y >= b.min.y - r && v.y <= b.max.y + r && new Vector2(v.x - c.x, v.z - c.z).magnitude < r + clearance) return false;
                return true;
            }

            static bool IsColumn(Bounds b, Bounds whole)
            {
                float horizontal = Mathf.Max(whole.extents.x, whole.extents.z) * 2, small = Mathf.Min(whole.extents.x, whole.extents.z) * 2;
                return b.size.y >= 1.5f * horizontal && small >= 0.6f * horizontal && horizontal < 1.5f;
            }

            /// <summary>A thin oriented box lying on a piece of surface: u and v span the surface, n points out of it.</summary>
            public struct Slab
            {
                public Vector3 Origin, U, V, N;
                public float MinU, MaxU, MinV, MaxV, MinN, MaxN;
                public Vector3 Center => Origin + U * ((MinU + MaxU) * 0.5f) + V * ((MinV + MaxV) * 0.5f) + N * ((MinN + MaxN) * 0.5f);
            }

            const float CellSize = 0.4f;     // surface is cut into pieces about this big, so curved walls and arches follow
            const float Solid = 0.35f;       // how far a slab reaches into the solid behind a surface (a fast gust must not tunnel through)
            const float Skin = 0.001f;       // and in front of it
            const float Window = 0.04f;      // vertices deeper than this behind a surface are taken to be on its far side

            sealed class Cluster
            {
                public Vector3 Normal, Point;
                public readonly List<int> Triangles = new List<int>();
            }

            /// <summary>
            /// Cuts the surface into small, nearly flat pieces and fits an oriented box to each. A box covers its
            /// triangles on the side the cloth is on and reaches <see cref="Solid"/> into the surface behind; free
            /// vertices the rest pose already puts inside one move its front face back (or drop it).
            /// </summary>
            static List<Slab> FitSlabs(List<Vector3[]> triangles, List<Vector3> free, float thickness)
            {
                var cells = new Dictionary<Vector3Int, List<Cluster>>();
                var normals = new Vector3[triangles.Count];
                for (int t = 0; t < triangles.Count; t++)
                {
                    var tri = triangles[t];
                    var n = Vector3.Cross(tri[1] - tri[0], tri[2] - tri[0]);
                    if (n.sqrMagnitude < 1e-12f) continue;
                    n.Normalize();
                    normals[t] = n;
                    var c = (tri[0] + tri[1] + tri[2]) / 3f;
                    var key = new Vector3Int(Mathf.FloorToInt(c.x / CellSize), Mathf.FloorToInt(c.y / CellSize), Mathf.FloorToInt(c.z / CellSize));
                    if (!cells.TryGetValue(key, out var list)) cells[key] = list = new List<Cluster>();
                    Cluster found = null;
                    foreach (var cl in list)
                        if (Vector3.Dot(n, cl.Normal) > 0.93f && Mathf.Abs(Vector3.Dot(c - cl.Point, cl.Normal)) < 0.08f) { found = cl; break; }
                    if (found == null) list.Add(found = new Cluster { Normal = n, Point = c });
                    found.Triangles.Add(t);
                }
                var slabs = new List<Slab>();
                foreach (var list in cells.Values)
                    foreach (var cl in list)
                    {
                        var n = Vector3.zero;
                        foreach (int t in cl.Triangles) n += normals[t];
                        if (n.sqrMagnitude < 1e-12f) continue;
                        n.Normalize();
                        var u = Vector3.Cross(n, Mathf.Abs(n.y) < 0.95f ? Vector3.up : Vector3.right).normalized;
                        var v = Vector3.Cross(n, u);
                        var slab = new Slab { Origin = cl.Point, U = u, V = v, N = n, MinU = float.MaxValue, MinV = float.MaxValue, MinN = float.MaxValue, MaxU = float.MinValue, MaxV = float.MinValue, MaxN = float.MinValue };
                        foreach (int t in cl.Triangles)
                            foreach (var p in triangles[t])
                            {
                                var d = p - cl.Point;
                                float a = Vector3.Dot(d, u), b = Vector3.Dot(d, v), h = Vector3.Dot(d, n);
                                slab.MinU = Mathf.Min(slab.MinU, a); slab.MaxU = Mathf.Max(slab.MaxU, a);
                                slab.MinV = Mathf.Min(slab.MinV, b); slab.MaxV = Mathf.Max(slab.MaxV, b);
                                slab.MinN = Mathf.Min(slab.MinN, h); slab.MaxN = Mathf.Max(slab.MaxN, h);
                            }
                        // Small bits (leaves, trim, rivets) are not worth a collider.
                        if ((slab.MaxU - slab.MinU) * (slab.MaxV - slab.MinV) < 0.02f) continue;
                        if (FrontOff(ref slab, free, thickness)) slabs.Add(slab);
                    }
                return slabs;
            }

            // Chooses the side of the surface the cloth is on, gives the slab its depth, and keeps free vertices out of it.
            static bool FrontOff(ref Slab s, List<Vector3> free, float thickness)
            {
                float clearance = thickness + 0.005f;
                float side = 0;
                int near = 0;
                foreach (var p in free)
                {
                    var d = p - s.Origin;
                    float a = Vector3.Dot(d, s.U), b = Vector3.Dot(d, s.V), h = Vector3.Dot(d, s.N);
                    // Only vertices right over the surface say which side the cloth is on (one hanging past an edge says nothing).
                    if (a < s.MinU - 0.02f || a > s.MaxU + 0.02f || b < s.MinV - 0.02f || b > s.MaxV + 0.02f || Mathf.Abs(h) > 0.25f) continue;
                    side += h - (s.MinN + s.MaxN) * 0.5f;
                    near++;
                }
                float sign = near == 0 || side >= 0 ? 1 : -1; // surfaces face the open side; that is where unseen cloth goes
                // Stored on the n axis facing the cloth: front = toward the cloth.
                float front = sign > 0 ? s.MaxN + Skin : -(s.MinN - Skin);
                float back = sign > 0 ? s.MinN - Solid : -(s.MaxN + Solid);
                float surface = front - Skin;
                foreach (var p in free)
                {
                    var d = p - s.Origin;
                    float a = Vector3.Dot(d, s.U), b = Vector3.Dot(d, s.V), h = Vector3.Dot(d, s.N) * sign;
                    if (a < s.MinU - clearance || a > s.MaxU + clearance || b < s.MinV - clearance || b > s.MaxV + clearance) continue;
                    // In front of the surface (h >= 0) the solver lifts a vertex out to the collision thickness; only
                    // vertices the model already puts inside the surface need the face moved behind them.
                    // Vertices at or just behind the surface are pushed out by the solver (the free distance allows it);
                    // deeper ones are on the far side of a thin surface: the slab stops short of them.
                    if (h >= surface - Window || h > front + clearance) continue;
                    if (h > back) back = h + clearance;
                }
                if (front - back < 0.03f) return false;
                if (sign > 0) { s.MinN = back; s.MaxN = front; }
                else { s.MinN = -front; s.MaxN = -back; }
                return true;
            }

            AgesClothShape Box(Slab s)
            {
                var c = s.Center;
                var e = new Vector3(s.MaxU - s.MinU, s.MaxV - s.MinV, s.MaxN - s.MinN) * 0.5f + Vector3.one * 0.005f;
                string key = $"s{c.x:F2},{c.y:F2},{c.z:F2},{e.x:F2},{e.y:F2},{e.z:F2},{s.N.x:F2},{s.N.y:F2},{s.N.z:F2}";
                if (_shapes.TryGetValue(key, out var found) && found) return found;
                var go = NewShapeObject();
                go.transform.SetPositionAndRotation(c, Quaternion.LookRotation(s.N, s.V));
                var shape = Undo.AddComponent<AgesClothShape>(go);
                shape.type = ClothShapeType.Box;
                shape.halfExtents = e;
                shape.MarkChanged();
                _shapes[key] = shape;
                return shape;
            }

            AgesClothShape Column(Bounds b, Bounds whole)
            {
                var c = new Vector3(whole.center.x, b.center.y, whole.center.z);
                var e = new Vector3(whole.extents.x, b.extents.y, whole.extents.z);
                string key = $"c{c.x:F2},{c.y:F2},{c.z:F2},{e.x:F2},{e.y:F2},{e.z:F2}";
                if (_shapes.TryGetValue(key, out var found) && found) return found;
                var go = NewShapeObject();
                go.transform.position = c;
                var shape = Undo.AddComponent<AgesClothShape>(go);
                float r = Mathf.Max(0.02f, (e.x + e.z) * 0.5f);
                shape.type = ClothShapeType.Capsule;
                shape.radius = r;
                shape.length = Mathf.Max(0, e.y * 2 - 2 * r);
                shape.MarkChanged();
                _shapes[key] = shape;
                return shape;
            }

            GameObject NewShapeObject()
            {
                if (!_container)
                {
                    _container = new GameObject(ContainerName);
                    Undo.RegisterCreatedObjectUndo(_container, UndoName);
                }
                var go = new GameObject("Collider " + (_shapes.Count + 1));
                Undo.RegisterCreatedObjectUndo(go, UndoName);
                go.transform.SetParent(_container.transform, false);
                return go;
            }

            /// <summary>Connected patches (triangles sharing a vertex position): the patch clipped to the area, the whole patch, and its triangles.</summary>
            static List<(Bounds clipped, Bounds whole)> Patches(List<Vector3[]> triangles, Bounds area, out List<List<int>> members)
            {
                var parent = new int[triangles.Count];
                for (int i = 0; i < parent.Length; i++) parent[i] = i;
                int Find(int x)
                {
                    while (parent[x] != x) x = parent[x] = parent[parent[x]];
                    return x;
                }
                var seen = new Dictionary<Vector3Int, int>();
                for (int t = 0; t < triangles.Count; t++)
                    foreach (var v in triangles[t])
                    {
                        var key = new Vector3Int(Mathf.RoundToInt(v.x * 100), Mathf.RoundToInt(v.y * 100), Mathf.RoundToInt(v.z * 100));
                        if (seen.TryGetValue(key, out int other)) parent[Find(t)] = Find(other);
                        else seen[key] = t;
                    }
                var clipped = new Dictionary<int, Bounds>();
                var whole = new Dictionary<int, Bounds>();
                var tris = new Dictionary<int, List<int>>();
                for (int t = 0; t < triangles.Count; t++)
                {
                    int root = Find(t);
                    if (!tris.TryGetValue(root, out var list)) tris[root] = list = new List<int>();
                    list.Add(t);
                    foreach (var v in triangles[t])
                    {
                        if (whole.TryGetValue(root, out var w)) { w.Encapsulate(v); whole[root] = w; }
                        else whole[root] = new Bounds(v, Vector3.zero);
                        var p = area.ClosestPoint(v); // clip to the area around the cloth
                        if (clipped.TryGetValue(root, out var b)) { b.Encapsulate(p); clipped[root] = b; }
                        else clipped[root] = new Bounds(p, Vector3.zero);
                    }
                }
                var result = new List<(Bounds, Bounds)>();
                members = new List<List<int>>();
                foreach (var kv in clipped)
                {
                    result.Add((kv.Value, whole[kv.Key]));
                    members.Add(tris[kv.Key]);
                }
                return result;
            }

            /// <summary>Removes shapes under the container that no cloth uses any more, and the empty container.</summary>
            public static void Cleanup()
            {
                var container = GameObject.Find(ContainerName);
                if (!container) return;
                var used = new HashSet<AgesClothShape>();
                foreach (var cloth in Object.FindObjectsByType<AgesCloth>(FindObjectsInactive.Include))
                    foreach (var s in cloth.shapes) used.Add(s);
                foreach (var shape in container.GetComponentsInChildren<AgesClothShape>(true))
                    if (!used.Contains(shape)) Undo.DestroyObjectImmediate(shape.gameObject);
                if (container.transform.childCount == 0) Undo.DestroyObjectImmediate(container);
            }
        }

        /// <summary>Adds an AgesClothWind when the scene has none; follows the wind system's directional source if installed.</summary>
        static void HookWind(List<MakeClothResult> made)
        {
            if (Object.FindAnyObjectByType<AgesClothWind>()) return;
            var go = new GameObject("Cloth Wind");
            Undo.RegisterCreatedObjectUndo(go, UndoName);
            var wind = go.AddComponent<AgesClothWind>();
            wind.speed = 3f;
            wind.gustStrength = 0.5f;
            go.transform.rotation = Quaternion.LookRotation(new Vector3(0.6f, 0, 0.8f));
            var center = Vector3.zero;
            foreach (var r in made) center += r.clothObject.transform.position / made.Count;
            go.transform.position = center;

            // The wind system, when it is installed, decides the direction and strength.
            var type = Type.GetType("Ages.Wind.WindSource, Ages.Wind.Runtime");
            if (type == null) return;
            foreach (Component source in Object.FindObjectsByType(type, FindObjectsInactive.Exclude))
            {
                var t = source.GetType();
                bool directional = t.GetField("type")?.GetValue(source)?.ToString() == "Directional";
                if (t.GetField("speed")?.GetValue(source) is float speed) wind.speed = Mathf.Clamp(speed, 1f, 12f);
                go.transform.rotation = directional
                    ? source.transform.rotation
                    : Quaternion.LookRotation(Vector3.ProjectOnPlane(center - source.transform.position, Vector3.up) is var d && d.sqrMagnitude > 1e-4f ? d : Vector3.forward);
                break;
            }
        }
    }
}
