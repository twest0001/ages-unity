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
        /// <summary>Pick the settings preset from the size (curtain, banner or flag).</summary>
        public bool autoPreset;
        /// <summary>The preset when autoPreset is off.</summary>
        public ClothPreset preset;
        /// <summary>Add an AgesClothWind to the scene when it has none (aligned with the wind system when it is installed).</summary>
        public bool hookWind;
        /// <summary>Vertices closer than this are welded for the simulation, in millimeters.</summary>
        public float weldMillimetres;

        public static MakeClothOptions Default => new MakeClothOptions
        {
            pinTop = true, pinBand = 0.03f, pinNearGeometry = true, nearDistance = 0.04f,
            autoPreset = true, preset = ClothPreset.Curtain, hookWind = true, weldMillimetres = 1f,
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
        public int vertices, pinned, nearPinned;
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
            smr.sharedMaterials = materials;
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
            ClothBuilder.Build(asset, smr, build);

            var result = new MakeClothResult
            {
                source = source, clothObject = go, asset = asset, preset = preset,
                size = bounds.size, vertices = asset.lods[0].positions.Length,
            };
            var skip = new HashSet<GameObject> { source, go };
            var near = options.pinNearGeometry ? (geometry ?? new SceneGeometry(skip)).Triangles(bounds, options.nearDistance) : null;
            for (int l = 0; l < asset.lods.Count; l++)
            {
                Pins(asset.lods[l], matrix, scale, bounds, options, near, preset, out int top, out int nearCount);
                if (l == 0)
                {
                    result.pinned = top + nearCount;
                    result.nearPinned = nearCount;
                }
            }

            string path = AgesPaths.Unique(AgesPaths.ForObject(source, "Cloth"), source.name + "Cloth");
            asset.name = Path.GetFileNameWithoutExtension(path);
            var settings = ClothPresets.Create(preset);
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
            List<Vector3[]> near, ClothPreset preset, out int topCount, out int nearCount)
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
            if (o.pinTop && !flat)
                for (int i = 0; i < n; i++)
                    if (world[i].y >= bounds.max.y - band)
                    {
                        pinned[i] = true;
                        topCount++;
                    }
            if (near != null && near.Count > 0)
            {
                var hits = new List<int>();
                float limit = o.nearDistance * o.nearDistance;
                for (int i = 0; i < n; i++)
                {
                    if (pinned[i] || world[i].y < low + 0.4f * height) continue; // only the upper part hangs from something
                    foreach (var t in near)
                        if (DistanceSqr(world[i], t[0], t[1], t[2]) <= limit)
                        {
                            hits.Add(i);
                            break;
                        }
                }
                // Hugging a wall must not freeze the whole piece: then keep only the top third.
                bool tooMany = hits.Count + topCount > 0.4f * n;
                foreach (int i in hits)
                {
                    if (tooMany && world[i].y < bounds.max.y - 0.3f * height) continue;
                    pinned[i] = true;
                    nearCount++;
                }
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
                values[i] = Mathf.Max(0.02f / scale, Mathf.Clamp01(d / ramp) * free);
            }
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
            public List<Vector3[]> Triangles(Bounds bounds, float distance)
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
                            if (Mathf.Abs(normal.y) > 0.7f && normal.y > 0) continue;
                            result.Add(new[] { a, b, c });
                        }
                    }
                }
                return result;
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
