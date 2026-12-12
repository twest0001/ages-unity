// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Text;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Wind.Editor
{
    /// <summary>What Make Foliage Sway does.</summary>
    [Serializable]
    public struct MakeFoliageSwayOptions
    {
        /// <summary>Overall strength of every plant (1 = the default for each plant's size).</summary>
        public float strength;
        /// <summary>Add a Wind World and a directional Wind Source when the scene has no wind at all.</summary>
        public bool hookWind;
        /// <summary>Switch virtual geometry off for the plants it draws so they draw as ordinary meshes (virtual geometry cannot bend).</summary>
        public bool leaveVirtualGeometry;

        public static MakeFoliageSwayOptions Default => new MakeFoliageSwayOptions { strength = 1f, hookWind = true, leaveVirtualGeometry = true };
    }

    /// <summary>What Make Foliage Sway did for one plant.</summary>
    public sealed class FoliageSwayResult
    {
        public GameObject source;
        public AgesFoliageSway sway;
        public FoliageSwayKind kind;
        public Vector3 size;
        public int vertices, materialsSwapped;
        /// <summary>True when virtual geometry drew this plant and was switched off for it.</summary>
        public bool leftVirtualGeometry;
        public string error;
        public bool Ok => error == null;
    }

    /// <summary>What a run of Make Foliage Sway did to the scene, in words.</summary>
    public sealed class FoliageSwayReport
    {
        public readonly List<FoliageSwayResult> results = new List<FoliageSwayResult>();
        public string wind = "";
        public int Made => results.FindAll(r => r.Ok).Count;
        public int Vertices { get { int n = 0; foreach (var r in results) if (r.Ok) n += r.vertices; return n; } }
        public int LeftVirtualGeometry => results.FindAll(r => r.Ok && r.leftVirtualGeometry).Count;

        public string Summary()
        {
            var sb = new StringBuilder();
            int made = Made;
            if (made == 0) return "No plants were changed.";
            var kinds = new Dictionary<FoliageSwayKind, int>();
            foreach (var r in results) if (r.Ok) kinds[r.kind] = kinds.TryGetValue(r.kind, out var n) ? n + 1 : 1;
            sb.Append($"{made} plant{(made == 1 ? "" : "s")} now sway in the wind with a GPU vertex shader (");
            bool first = true;
            foreach (var kv in kinds) { sb.Append(first ? "" : ", ").Append($"{kv.Value} {kv.Key.ToString().ToLowerInvariant()}"); first = false; }
            sb.Append($"); {Vertices:N0} vertices are moved per pass, no CPU or memory cost per frame. ");
            sb.Append("Bone wind was not used: it needs a cooked species and instanced skinned foliage, which these plants are not. ");
            int vg = LeftVirtualGeometry;
            sb.Append(vg > 0
                ? $"{vg} of them were drawn by virtual geometry, which cannot bend: it was switched off for those and they draw as ordinary meshes. "
                : "None of them were drawn by virtual geometry. ");
            sb.Append(wind);
            return sb.ToString().Trim();
        }
    }

    /// <summary>
    /// One-click plant sway. Finds plant meshes in the open scenes (leaf materials that are cut out or two-sided, plant names,
    /// thin leaf geometry), gives them a copy of their material with GPU vertex sway, and lets the scene's wind drive it.
    /// Revert puts the original materials, renderers and static flags back.
    /// </summary>
    public static class MakeFoliageSway
    {
        public const string UndoName = "Make Foliage Sway";
        public const string ShaderName = "AGES/Wind/Foliage Sway Lit";
        const string VgTypeName = "VirtualGeometry.VirtualGeometryRenderer, VirtualGeometry.Runtime";
        const string ClothWindTypeName = "Ages.Cloth.AgesClothWind, Ages.Cloth";

        static readonly Regex s_PlantName = new Regex("plant|leaf|leaves|leafy|ivy|flower|foliage|bush|shrub|fern|vine|creeper|moss|blossom|petal|palm|herb|hedge|weed|sapling|bouquet|crown|canopy|treetop|twig|conifer|spruce",
            RegexOptions.IgnoreCase | RegexOptions.Compiled);
        static readonly Regex s_IvyName = new Regex("ivy|vine|creeper|climber|moss", RegexOptions.IgnoreCase | RegexOptions.Compiled);
        // Cut-out two-sided things that are not plants.
        static readonly Regex s_NotPlant = new Regex("chain|rope|fence|grate|grille|net\\b|mesh\\b|cloth|curtain|banner|flag|fabric|lattice|window|glass|railing|molding|moulding",
            RegexOptions.IgnoreCase | RegexOptions.Compiled);

        // ------------------------------------------------------------------ finding plants

        /// <summary>True when the object has a plain mesh renderer that is not swaying yet.</summary>
        public static bool CanMake(GameObject go)
        {
            if (!go || go.GetComponent<AgesFoliageSway>()) return false;
            var mr = go.GetComponent<MeshRenderer>();
            var mf = go.GetComponent<MeshFilter>();
            return mr && mf && mf.sharedMesh && HasSwayableMaterial(mr, out _);
        }

        /// <summary>The sway component on this object, if Make Foliage Sway made one.</summary>
        public static AgesFoliageSway FindMade(GameObject go) => go ? go.GetComponent<AgesFoliageSway>() : null;

        static bool IsLit(Material m) => m && m.shader && m.HasProperty("_BaseMap") && m.HasProperty("_Cull");

        static bool IsCutout(Material m) => m.HasProperty("_AlphaClip") ? m.GetFloat("_AlphaClip") > 0.5f : m.IsKeywordEnabled("_ALPHATEST_ON");

        static bool IsTwoSided(Material m) => Mathf.RoundToInt(m.GetFloat("_Cull")) == (int)UnityEngine.Rendering.CullMode.Off;

        static bool IsTransparent(Material m) => m.HasProperty("_Surface") && m.GetFloat("_Surface") > 0.5f;

        /// <summary>
        /// Whether one material is a leaf material. A plant name on the material counts; so does a plant name on the object
        /// together with a cut-out or two-sided material; so does a cut-out two-sided material with leaf-like geometry
        /// (<paramref name="thinGeometry"/>).
        /// </summary>
        public static bool IsLeafMaterial(Material m, string objectName, bool thinGeometry, bool crownGeometry = false)
        {
            if (!IsLit(m) || IsTransparent(m)) return false;
            bool cutout = IsCutout(m), twoSided = IsTwoSided(m);
            if (s_PlantName.IsMatch(m.name)) return cutout || twoSided || !s_NotPlant.IsMatch(m.name);
            if (s_PlantName.IsMatch(objectName) && (cutout || twoSided)) return true;
            if (s_NotPlant.IsMatch(m.name) || s_NotPlant.IsMatch(objectName)) return false;
            if (cutout && twoSided && thinGeometry) return true;
            // A tree crown a generator made: a green, lumpy mesh whatever it or its material is called.
            return crownGeometry && IsGreen(m);
        }

        /// <summary>A material whose base color is clearly green (a leaf tint).</summary>
        public static bool IsGreen(Material m)
        {
            if (!m) return false;
            Color c = m.HasProperty("_BaseColor") ? m.GetColor("_BaseColor") : m.HasProperty("_Color") ? m.GetColor("_Color") : Color.white;
            return c.g > 0.12f && c.g > c.r * 1.15f && c.g > c.b * 1.15f;
        }

        /// <summary>
        /// A lumpy organic mesh (a tree crown, a bush): a few dozen vertices at least, a size of 30 cm or more in every
        /// direction, and most of its surface not facing along an axis. Walls, floors, boxes and cylinders face along axes
        /// and do not count, so green painted buildings stay still.
        /// </summary>
        public static bool LooksLikeCrown(Mesh mesh, Vector3 scale)
        {
            if (!mesh || mesh.vertexCount < 30) return false;
            var size = Vector3.Scale(mesh.bounds.size, new Vector3(Mathf.Abs(scale.x), Mathf.Abs(scale.y), Mathf.Abs(scale.z)));
            if (size.x < 0.3f || size.y < 0.3f || size.z < 0.3f) return false;
            var v = mesh.vertices;
            var t = mesh.triangles;
            int count = t.Length / 3, organic = 0;
            if (count < 16) return false;
            for (int i = 0; i + 2 < t.Length; i += 3)
            {
                var n = Vector3.Cross(v[t[i + 1]] - v[t[i]], v[t[i + 2]] - v[t[i]]).normalized;
                if (Mathf.Max(Mathf.Abs(n.x), Mathf.Abs(n.y), Mathf.Abs(n.z)) < 0.93f) organic++;
            }
            return organic >= count * 0.7f;
        }

        static bool HasSwayableMaterial(MeshRenderer mr, out bool anyLeaf)
        {
            anyLeaf = false;
            if (!mr) return false;
            var mats = mr.sharedMaterials;
            string name = mr.name;
            bool thin = false, crown = false, thinKnown = false;
            foreach (var m in mats)
            {
                if (!IsLit(m)) continue;
                if (m.shader.name == ShaderName) continue;
                bool needGeometry = IsGreen(m) || (IsCutout(m) && IsTwoSided(m) && !s_PlantName.IsMatch(m.name) && !s_PlantName.IsMatch(name));
                if (needGeometry && !thinKnown)
                {
                    var mesh = mr.GetComponent<MeshFilter>().sharedMesh;
                    thin = LooksLikeLeaves(mesh, mr.transform.lossyScale);
                    crown = LooksLikeCrown(mesh, mr.transform.lossyScale);
                    thinKnown = true;
                }
                if (IsLeafMaterial(m, name, thin, crown)) { anyLeaf = true; return true; }
            }
            return false;
        }

        /// <summary>Many small triangles (leaf cards): at least a dozen, and a mean triangle area under 0.04 m² in the scene.</summary>
        public static bool LooksLikeLeaves(Mesh mesh, Vector3 scale)
        {
            if (!mesh) return false;
            var v = mesh.vertices;
            var t = mesh.triangles;
            int count = t.Length / 3;
            if (count < 12) return false;
            double area = 0;
            for (int i = 0; i + 2 < t.Length; i += 3)
            {
                var a = Vector3.Scale(v[t[i + 1]] - v[t[i]], scale);
                var b = Vector3.Scale(v[t[i + 2]] - v[t[i]], scale);
                area += Vector3.Cross(a, b).magnitude * 0.5;
            }
            return area / count < 0.04;
        }

        /// <summary>Mesh objects in the open scenes that look like plants and do not sway yet.</summary>
        public static List<GameObject> FindPlants()
        {
            var result = new List<GameObject>();
            foreach (var mr in Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Exclude))
            {
                if (!mr.gameObject.scene.IsValid() || mr.GetComponent<AgesFoliageSway>()) continue;
                if (mr.GetComponent<MeshFilter>()?.sharedMesh == null) continue;
                if (HasSwayableMaterial(mr, out _)) result.Add(mr.gameObject);
            }
            result.Sort((a, b) => string.CompareOrdinal(a.name, b.name));
            return result;
        }

        /// <summary>Plants in the open scenes that already sway (made by this tool).</summary>
        public static List<AgesFoliageSway> FindMadeAll()
        {
            var list = new List<AgesFoliageSway>(Object.FindObjectsByType<AgesFoliageSway>(FindObjectsInactive.Include));
            list.RemoveAll(s => !s.gameObject.scene.IsValid());
            return list;
        }

        // ------------------------------------------------------------------ choosing the sway

        /// <summary>Ivy and climbers (by name or flat and tall), shrubs (over 1.5 m), else potted plants.</summary>
        public static FoliageSwayKind PickKind(string name, Vector3 size)
        {
            if (s_IvyName.IsMatch(name)) return FoliageSwayKind.Ivy;
            float large = Mathf.Max(size.x, size.y, size.z);
            float thin = Mathf.Min(size.x, size.z);
            if (size.y > 1f && thin < 0.15f * large) return FoliageSwayKind.Ivy;
            return size.y > 1.5f ? FoliageSwayKind.Shrub : FoliageSwayKind.Potted;
        }

        /// <summary>Sway settings for a plant kind and height. Sizes are meters.</summary>
        public static void Settings(FoliageSwayKind kind, float height, out float lean, out float stiffness, out float flutter, out float frequency)
        {
            switch (kind)
            {
                case FoliageSwayKind.Ivy:
                    lean = 0.015f; stiffness = 1f; flutter = Mathf.Clamp(0.012f * height, 0.015f, 0.06f); frequency = 0.9f; break;
                case FoliageSwayKind.Shrub:
                    lean = 0.07f; stiffness = 2.2f; flutter = Mathf.Clamp(0.01f * height, 0.015f, 0.05f); frequency = 0.45f; break;
                default:
                    lean = 0.12f; stiffness = 1.5f; flutter = Mathf.Clamp(0.02f * height, 0.008f, 0.03f); frequency = 0.8f; break;
            }
        }

        // ------------------------------------------------------------------ making

        /// <summary>Makes every target sway with one Undo step.</summary>
        public static FoliageSwayReport MakeAll(IReadOnlyList<GameObject> targets, MakeFoliageSwayOptions options, Func<float, string, bool> progress = null)
        {
            var report = new FoliageSwayReport();
            if (targets == null || targets.Count == 0) return report;
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName(UndoName);
            var swaps = new Dictionary<Material, Material>();
            for (int i = 0; i < targets.Count; i++)
            {
                if (progress != null && progress(i / (float)targets.Count, $"{targets[i].name} ({i + 1} of {targets.Count})")) break;
                FoliageSwayResult r;
                try { r = Make(targets[i], options, swaps); }
                catch (Exception e) when (e is ArgumentException || e is InvalidOperationException)
                {
                    r = new FoliageSwayResult { source = targets[i], error = e.Message };
                }
                report.results.Add(r);
            }
            report.wind = report.Made > 0 && options.hookWind ? HookWind(report) : DescribeWind(report);
            Undo.CollapseUndoOperations(group);
            foreach (var r in report.results)
                if (!r.Ok) Debug.LogWarning($"[ages] Make Foliage Sway skipped '{(r.source ? r.source.name : "?")}': {r.error}", r.source);
            return report;
        }

        /// <summary>Makes one plant sway (no Undo grouping; see MakeAll).</summary>
        public static FoliageSwayResult Make(GameObject source, MakeFoliageSwayOptions options, Dictionary<Material, Material> swaps = null)
        {
            if (!source) throw new ArgumentException("no object");
            var mr = source.GetComponent<MeshRenderer>();
            var mf = source.GetComponent<MeshFilter>();
            if (!mr || !mf || !mf.sharedMesh) throw new ArgumentException($"'{source.name}' has no mesh renderer");
            if (source.GetComponent<AgesFoliageSway>()) throw new ArgumentException($"'{source.name}' already sways");
            var shader = Shader.Find(ShaderName);
            if (!shader) throw new InvalidOperationException($"the shader '{ShaderName}' was not found; reimport the AGES Wind package");
            swaps ??= new Dictionary<Material, Material>();

            var materials = mr.sharedMaterials;
            bool thin = LooksLikeLeaves(mf.sharedMesh, source.transform.lossyScale);
            bool crown = LooksLikeCrown(mf.sharedMesh, source.transform.lossyScale);
            var replaced = (Material[])materials.Clone();
            int swapped = 0;
            for (int i = 0; i < materials.Length; i++)
            {
                var m = materials[i];
                if (!IsLit(m) || m.shader.name == ShaderName || !IsLeafMaterial(m, source.name, thin, crown)) continue;
                if (!swaps.TryGetValue(m, out var copy) || !copy) swaps[m] = copy = SwayMaterial(m, shader, source);
                replaced[i] = copy;
                swapped++;
            }
            if (swapped == 0) throw new ArgumentException($"'{source.name}' has no leaf material that URP Lit can sway (transparent and custom shaders are skipped)");

            var bounds = mr.bounds;
            var kind = PickKind(source.name, bounds.size);
            Settings(kind, bounds.size.y, out float lean, out float stiffness, out float flutter, out float frequency);

            var result = new FoliageSwayResult
            {
                source = source, kind = kind, size = bounds.size, materialsSwapped = swapped,
                vertices = VertexCount(mf.sharedMesh),
            };

            // Virtual geometry cannot bend: where it draws this plant, it steps aside and the ordinary mesh draws.
            var switchedOff = new List<Behaviour>();
            if (options.leaveVirtualGeometry)
            {
                var vgType = Type.GetType(VgTypeName);
                if (vgType != null)
                    foreach (var b in source.GetComponents(vgType))
                    {
                        var behaviour = (Behaviour)b;
                        if (!behaviour.enabled) continue;
                        Undo.RecordObject(behaviour, UndoName);
                        behaviour.enabled = false;
                        EditorUtility.SetDirty(behaviour);
                        switchedOff.Add(behaviour);
                        result.leftVirtualGeometry = true;
                    }
            }

            var sway = Undo.AddComponent<AgesFoliageSway>(source);
            sway.plant = mr;
            sway.originalMaterials = materials;
            sway.switchedOff = switchedOff.ToArray();
            sway.originalMotionVectors = mr.motionVectorGenerationMode;
            sway.originalStaticFlags = (int)GameObjectUtility.GetStaticEditorFlags(source);
            sway.kind = kind;
            sway.strength = Mathf.Max(0, options.strength);
            sway.lean = lean; sway.stiffness = stiffness; sway.flutter = flutter; sway.frequency = frequency;
            sway.baseY = bounds.min.y;
            sway.height = Mathf.Max(0.05f, bounds.size.y);

            Undo.RecordObject(mr, UndoName);
            mr.sharedMaterials = replaced;
            // The ordinary mesh must draw (virtual geometry may have hidden it) and must not be merged into a static batch.
            mr.enabled = true;
            mr.motionVectorGenerationMode = MotionVectorGenerationMode.Camera;
            EditorUtility.SetDirty(mr);
            var flags = GameObjectUtility.GetStaticEditorFlags(source);
            if ((flags & StaticEditorFlags.BatchingStatic) != 0)
            {
                Undo.RecordObject(source, UndoName);
                GameObjectUtility.SetStaticEditorFlags(source, flags & ~StaticEditorFlags.BatchingStatic);
            }
            if (PrefabUtility.IsPartOfPrefabInstance(mr)) PrefabUtility.RecordPrefabInstancePropertyModifications(mr);
            sway.Apply();
            result.sway = sway;
            return result;
        }

        static int VertexCount(Mesh mesh) => mesh ? mesh.vertexCount : 0;

        /// <summary>A copy of a URP Lit material on the sway shader, saved next to the scene's AGES data and shared by every plant using the material.</summary>
        static Material SwayMaterial(Material source, Shader shader, GameObject owner)
        {
            string folder = AgesPaths.ForObject(owner, "Foliage");
            string baseName = string.IsNullOrWhiteSpace(source.name) ? "Plant" : source.name.Trim();
            string existing = $"{folder}/{baseName} Sway.mat";
            var copy = AssetDatabase.LoadAssetAtPath<Material>(existing);
            if (!copy)
            {
                AgesPaths.Ensure(folder);
                copy = new Material(shader) { name = baseName + " Sway" };
                AssetDatabase.CreateAsset(copy, existing);
            }
            else copy.shader = shader;
            copy.CopyPropertiesFromMaterial(source);
            copy.shaderKeywords = source.shaderKeywords;
            copy.renderQueue = source.renderQueue;
            EditorUtility.SetDirty(copy);
            AssetDatabase.SaveAssetIfDirty(copy);
            return copy;
        }

        /// <summary>Puts the original materials, renderer settings, static flags and virtual geometry back and removes the sway (one Undo step).</summary>
        public static int Revert(IEnumerable<GameObject> objects)
        {
            var found = new List<AgesFoliageSway>();
            foreach (var go in objects)
            {
                var s = FindMade(go);
                if (s && !found.Contains(s)) found.Add(s);
            }
            if (found.Count == 0) return 0;
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName("Revert Foliage Sway");
            foreach (var s in found)
            {
                var mr = s.plant;
                if (mr)
                {
                    Undo.RecordObject(mr, "Revert Foliage Sway");
                    if (s.originalMaterials != null && s.originalMaterials.Length > 0) mr.sharedMaterials = s.originalMaterials;
                    mr.motionVectorGenerationMode = s.originalMotionVectors;
                    EditorUtility.SetDirty(mr);
                    if (PrefabUtility.IsPartOfPrefabInstance(mr)) PrefabUtility.RecordPrefabInstancePropertyModifications(mr);
                }
                if (s.originalStaticFlags >= 0)
                {
                    Undo.RecordObject(s.gameObject, "Revert Foliage Sway");
                    GameObjectUtility.SetStaticEditorFlags(s.gameObject, (StaticEditorFlags)s.originalStaticFlags);
                }
                foreach (var b in s.switchedOff)
                {
                    if (!b) continue;
                    Undo.RecordObject(b, "Revert Foliage Sway");
                    b.enabled = true;
                    EditorUtility.SetDirty(b);
                }
                if (mr) mr.SetPropertyBlock(null);
                Undo.DestroyObjectImmediate(s);
            }
            Undo.CollapseUndoOperations(group);
            return found.Count;
        }

        // ------------------------------------------------------------------ wind

        static bool HasClothWind()
        {
            var type = Type.GetType(ClothWindTypeName);
            return type != null && Object.FindAnyObjectByType(type) != null;
        }

        static string DescribeWind(FoliageSwayReport report)
        {
            if (Object.FindAnyObjectByType<WindWorld>() != null && HasClothWind())
                return "Wind: the plants follow the stronger of the Wind World and the Cloth Wind, so they and the cloth feel one wind.";
            if (Object.FindAnyObjectByType<WindWorld>() != null) return "Wind: the plants follow the Wind World.";
            if (HasClothWind()) return "Wind: the plants follow the same Cloth Wind that moves the cloth.";
            return "Wind: the scene has no wind yet; add a Wind World with a Wind Source (GameObject > AGES > Wind) or press Make again with 'Add wind to the scene' on.";
        }

        /// <summary>Adds a Wind World and a directional Wind Source when the scene has no wind; returns a sentence saying what the plants follow.</summary>
        static string HookWind(FoliageSwayReport report)
        {
            if (Object.FindAnyObjectByType<WindWorld>() == null && !HasClothWind())
            {
                AddWind();
                return "Wind: the scene had none, so a Wind World with a directional Wind Source was added (4 m/s); the plants follow it.";
            }
            return DescribeWind(report);
        }

        /// <summary>True when the scene has a Wind World or a Cloth Wind for the plants to follow.</summary>
        public static bool SceneHasWind() => Object.FindAnyObjectByType<WindWorld>() != null || HasClothWind();

        /// <summary>Adds a Wind World with a directional Wind Source (4 m/s) to the active scene.</summary>
        public static GameObject AddWind()
        {
            var go = new GameObject("Wind World", typeof(WindWorld));
            Undo.RegisterCreatedObjectUndo(go, UndoName);
            var source = new GameObject("Wind Source", typeof(WindSource));
            Undo.RegisterCreatedObjectUndo(source, UndoName);
            source.transform.SetParent(go.transform, false);
            source.transform.rotation = Quaternion.LookRotation(new Vector3(0.6f, 0, 0.8f));
            var ws = source.GetComponent<WindSource>();
            ws.type = WindSource.SourceType.Directional;
            ws.speed = 4f;
            return go;
        }
    }
}
