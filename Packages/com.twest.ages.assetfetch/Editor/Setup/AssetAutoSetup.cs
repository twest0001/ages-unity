// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditorInternal;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    public sealed class SetupRequest
    {
        /// <summary>Project folder holding the asset's files, for example Assets/AGES/Asset Library/Crate.</summary>
        public string Folder;
        public string Name;
        public AssetKind Kind = AssetKind.Model;
        /// <summary>Real size in metres when the source states it (zero when not).</summary>
        public Vector3 StatedSizeMeters;
        /// <summary>Tags and categories from the source: they help pick the category and the material.</summary>
        public List<string> Words = new List<string>();
        public AssetSetupOptions Options = new AssetSetupOptions();
        public string SourceName = "";
        public string SourceAssetId = "";
        public string LicenceRecordId = "";
    }

    public sealed class SetupResult
    {
        public bool Ok;
        public string MainAssetPath = "";
        public AssetCategory Category;
        public float ScaleFactor = 1f;
        /// <summary>Why the scale is what it is, in one sentence.</summary>
        public string ScaleNote = "";
        /// <summary>The model's size as the file has it, before scaling.</summary>
        public Vector3 FileSizeMeters;
        public Vector3 SizeMeters;
        public float MassKg;
        public int Triangles;
        public int LodCount;
        public string Collider = "none";
        public bool VirtualGeometry;
        public int Materials;
        /// <summary>What the setup did, one line each.</summary>
        public List<string> Notes = new List<string>();
        /// <summary>Things the user should look at.</summary>
        public List<string> Warnings = new List<string>();
        public string Error = "";
    }

    /// <summary>
    /// The automatic setup of one downloaded asset: import settings, real-world scale and bottom pivot, URP Lit materials from the
    /// texture files, LODs or virtual geometry, colliders, mass, category tag and a prefab. Material-only assets (surfaces) and
    /// HDRIs get a material. Everything it creates sits in the asset's own folder.
    /// </summary>
    public static class AssetAutoSetup
    {
        static readonly string[] s_modelExt = { ".fbx", ".glb", ".gltf", ".obj", ".dae" };
        public const string GeneratedDir = "Generated";
        public const string SourceDir = "Source";

        static string Abs(string assetPath) => Path.Combine(Path.GetDirectoryName(Application.dataPath), assetPath);

        public static SetupResult Run(SetupRequest req)
        {
            var res = new SetupResult();
            try
            {
                AssetDatabase.ImportAsset(req.Folder, ImportAssetOptions.ImportRecursive | ImportAssetOptions.ForceSynchronousImport);
                string scanRoot = Directory.Exists(Abs(req.Folder + "/" + SourceDir)) ? req.Folder + "/" + SourceDir : req.Folder;
                var files = Directory.GetFiles(Abs(scanRoot), "*", SearchOption.AllDirectories)
                    .Select(f => req.Folder + f.Substring(Abs(req.Folder).Length).Replace('\\', '/'))
                    .Where(f => !f.Contains("/" + GeneratedDir + "/") && !f.EndsWith(".meta")).OrderBy(f => f, StringComparer.Ordinal).ToList();

                var models = files.Where(f => s_modelExt.Contains(Path.GetExtension(f).ToLowerInvariant())).ToList();
                var hdris = files.Where(f => new[] { ".hdr", ".exr" }.Contains(Path.GetExtension(f).ToLowerInvariant())).ToList();
                var sets = TextureSets.Group(files);

                if (req.Kind == AssetKind.Hdri || (models.Count == 0 && sets.Count == 0 && hdris.Count > 0)) SetupHdri(req, hdris, res);
                else if (models.Count == 0) SetupSurface(req, sets, res);
                else SetupModel(req, models, sets, files, res);
            }
            catch (Exception e)
            {
                res.Ok = false;
                res.Error = e.GetType().Name + ": " + e.Message;
                Debug.LogException(e);
            }
            return res;
        }

        /// <summary>
        /// Sets a prefab that Asset Fetch made up again from its source files with another size: the largest side becomes
        /// <paramref name="largestSideMeters"/>, or 0 for the automatic scale. Category, source and license link are kept; the prefab
        /// keeps its path and guid.
        /// </summary>
        public static SetupResult Rescale(string prefabPath, AgesAssetInfo info, float largestSideMeters)
        {
            var options = AssetSetupOptions.Load();
            options.realWorldScale = true;
            options.sizeOverrideMeters = Mathf.Max(0f, largestSideMeters);
            options.autoCategory = false;
            options.category = info.category;
            var res = Run(new SetupRequest
            {
                Folder = Path.GetDirectoryName(prefabPath).Replace('\\', '/'), Name = Path.GetFileNameWithoutExtension(prefabPath),
                Options = options, Words = string.IsNullOrEmpty(info.material) ? new List<string>() : new List<string> { info.material },
                SourceName = info.source, SourceAssetId = info.sourceAssetId, LicenceRecordId = info.licenceRecordId,
            });
            return res;
        }

        // ---------------------------------------------------------------------------------------------- surfaces and HDRIs

        static void SetupSurface(SetupRequest req, List<TextureSet> sets, SetupResult res)
        {
            if (sets.Count == 0) { res.Error = "No texture maps were found in " + req.Folder + "."; return; }
            var o = req.Options;
            string matFolder = req.Folder + "/Materials", gen = req.Folder + "/" + GeneratedDir;
            bool two = o.forceTwoSided || (o.autoTwoSided && (SetupRules.WantsTwoSided(Words(req)) || sets.Any(s => s.Has(MapKind.Opacity))));
            foreach (var set in sets)
            {
                string name = sets.Count == 1 ? AssetSources.SafeName(req.Name) : AssetSources.SafeName(req.Name + "_" + set.Key);
                var mat = MaterialBuilder.FromSet(set, name, matFolder, gen, o, two, res.Notes);
                res.Materials++;
                if (res.MainAssetPath.Length == 0) res.MainAssetPath = AssetDatabase.GetAssetPath(mat);
            }
            res.Notes.Add($"{res.Materials} URP Lit material(s) created" + (two ? ", two-sided." : "."));
            AssetDatabase.SaveAssets();
            res.Ok = true;
        }

        static void SetupHdri(SetupRequest req, List<string> hdris, SetupResult res)
        {
            if (hdris.Count == 0) { res.Error = "No HDR or EXR image was found in " + req.Folder + "."; return; }
            var tex = AssetDatabase.LoadAssetAtPath<Texture>(hdris[0]);
            var shader = Shader.Find("Skybox/Panoramic");
            if (tex == null || shader == null) { res.Error = "The HDRI or the Skybox/Panoramic shader could not be loaded."; return; }
            var mat = new Material(shader) { name = AssetSources.SafeName(req.Name) };
            mat.SetTexture("_MainTex", tex);
            mat.SetFloat("_Mapping", 1f); // latitude-longitude
            mat.SetFloat("_ImageType", 0f); // 360 degrees
            string path = req.Folder + "/" + mat.name + "_Sky.mat";
            AssetDatabase.CreateAsset(mat, AssetDatabase.GenerateUniqueAssetPath(path));
            res.MainAssetPath = AssetDatabase.GetAssetPath(mat);
            res.Materials = 1;
            res.Notes.Add("Skybox material (Panoramic, lat-long) created. Assign it under Window > Rendering > Lighting > Environment.");
            res.Ok = true;
        }

        // ---------------------------------------------------------------------------------------------- models

        static List<string> Words(SetupRequest req) => new List<string> { req.Name }.Concat(req.Words).ToList();

        sealed class Geometry
        {
            public Vector3[] Vertices = new Vector3[0];
            public int[] Triangles = new int[0];
            public bool HasSkinned;
        }

        /// <summary>All mesh triangles of a hierarchy in the root's space (the root is at the origin with no rotation), but those of <paramref name="skip"/>.</summary>
        static Geometry Collect(GameObject root, HashSet<Renderer> skip = null)
        {
            var g = new Geometry();
            var v = new List<Vector3>();
            var t = new List<int>();
            foreach (var mf in root.GetComponentsInChildren<MeshFilter>())
            {
                var m = mf.sharedMesh;
                var renderer = mf.GetComponent<Renderer>();
                if (m == null || renderer == null || (skip != null && skip.Contains(renderer))) continue;
                var local = root.transform.worldToLocalMatrix * mf.transform.localToWorldMatrix;
                int offset = v.Count;
                foreach (var p in m.vertices) v.Add(local.MultiplyPoint3x4(p));
                bool flip = local.determinant < 0;
                for (int s = 0; s < m.subMeshCount; s++)
                {
                    if (m.GetTopology(s) != MeshTopology.Triangles) continue;
                    var tris = m.GetTriangles(s);
                    for (int i = 0; i + 2 < tris.Length; i += 3)
                    {
                        t.Add(offset + tris[i]);
                        t.Add(offset + tris[flip ? i + 2 : i + 1]);
                        t.Add(offset + tris[flip ? i + 1 : i + 2]);
                    }
                }
            }
            g.HasSkinned = root.GetComponentInChildren<SkinnedMeshRenderer>() != null;
            g.Vertices = v.ToArray();
            g.Triangles = t.ToArray();
            return g;
        }

        // Bounds from the mesh corners and the current transforms, so they are right even when renderer bounds are stale.
        static Bounds RendererBounds(GameObject root)
        {
            Bounds? b = null;
            foreach (var r in root.GetComponentsInChildren<Renderer>())
            {
                if (r is ParticleSystemRenderer) continue;
                Mesh mesh = r is SkinnedMeshRenderer smr ? smr.sharedMesh : r.TryGetComponent<MeshFilter>(out var mf) ? mf.sharedMesh : null;
                if (mesh == null)
                {
                    if (b == null) b = r.bounds; else { var bb0 = b.Value; bb0.Encapsulate(r.bounds); b = bb0; }
                    continue;
                }
                var m = r.transform.localToWorldMatrix;
                var mb = mesh.bounds;
                for (int i = 0; i < 8; i++)
                {
                    var c = mb.center + Vector3.Scale(mb.extents, new Vector3((i & 1) == 0 ? -1 : 1, (i & 2) == 0 ? -1 : 1, (i & 4) == 0 ? -1 : 1));
                    var w = m.MultiplyPoint3x4(c);
                    if (b == null) b = new Bounds(w, Vector3.zero); else { var bb = b.Value; bb.Encapsulate(w); b = bb; }
                }
            }
            return b ?? new Bounds(Vector3.zero, Vector3.zero);
        }

        static void SetupModel(SetupRequest req, List<string> models, List<TextureSet> sets, List<string> files, SetupResult res)
        {
            var o = req.Options;
            string name = AssetSources.SafeName(req.Name);
            string matFolder = req.Folder + "/Materials", meshFolder = req.Folder + "/Meshes", gen = req.Folder + "/" + GeneratedDir;

            // 1. Import settings of the primary model: prefer FBX, then GLB, then the rest; the largest file of that kind. Separate files
            // per LOD (name_LOD0.glb, name_LOD1.glb, ...) are one model: LOD0 is the primary, the others become its LOD levels.
            var lodFiles = LodFiles(models);
            string modelPath = lodFiles != null ? lodFiles[0]
                : models.OrderBy(m => Array.IndexOf(s_modelExt, Path.GetExtension(m).ToLowerInvariant())).ThenByDescending(m => new FileInfo(Abs(m)).Length).First();
            if (lodFiles != null)
            {
                res.Notes.Add($"{lodFiles.Count} LOD files ({string.Join(", ", lodFiles.Select(Path.GetFileName))}) set up as one model.");
                foreach (string lodFile in lodFiles.Skip(1))
                    if (AssetImporter.GetAtPath(lodFile) is ModelImporter li &&
                        (li.materialImportMode != ModelImporterMaterialImportMode.None || li.importCameras || li.importLights))
                    {
                        li.materialImportMode = ModelImporterMaterialImportMode.None;
                        li.importCameras = false;
                        li.importLights = false;
                        li.SaveAndReimport();
                    }
            }
            var importer = AssetImporter.GetAtPath(modelPath) as ModelImporter;
            bool readableBefore = false;
            if (importer != null)
            {
                readableBefore = importer.isReadable;
                bool changed = false;
                if (importer.materialImportMode != ModelImporterMaterialImportMode.None) { importer.materialImportMode = ModelImporterMaterialImportMode.None; changed = true; }
                if (importer.importCameras) { importer.importCameras = false; changed = true; }
                if (importer.importLights) { importer.importLights = false; changed = true; }
                if (importer.meshCompression != ModelImporterMeshCompression.Off) { importer.meshCompression = ModelImporterMeshCompression.Off; changed = true; }
                if (!importer.isReadable) { importer.isReadable = true; changed = true; }
                if (changed) importer.SaveAndReimport();
                res.Notes.Add($"{Path.GetFileName(modelPath)}: imported without its own materials; cameras and lights off.");
            }
            else if (modelPath.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) || modelPath.EndsWith(".gltf", StringComparison.OrdinalIgnoreCase))
                res.Notes.Add($"{Path.GetFileName(modelPath)}: glTF imported by glTFast; its materials are rebuilt as URP Lit.");
            var model = AssetDatabase.LoadAssetAtPath<GameObject>(modelPath);
            if (model == null)
            {
                res.Error = Path.GetExtension(modelPath).Equals(".glb", StringComparison.OrdinalIgnoreCase) || Path.GetExtension(modelPath).Equals(".gltf", StringComparison.OrdinalIgnoreCase)
                    ? (Type.GetType("GLTFast.GltfImport, glTFast") != null
                        ? "glTFast could not import " + modelPath + ". Select the file in the Project window to see its import report."
                        : "Unity cannot read glTF files without the glTFast package. Install it (Package Manager > com.unity.cloud.gltfast), then run setup again.")
                    : "Unity could not import " + modelPath + ".";
                return;
            }

            var root = new GameObject(name);
            try
            {
                var inst = (GameObject)PrefabUtility.InstantiatePrefab(model, root.transform);
                inst.transform.localPosition = Vector3.zero;

                // 2. Real-world scale.
                var measured = RendererBounds(root).size;
                float measuredMax = Mathf.Max(measured.x, measured.y, measured.z);
                float statedMax = o.sizeOverrideMeters > 0 ? o.sizeOverrideMeters : Mathf.Max(req.StatedSizeMeters.x, req.StatedSizeMeters.y, req.StatedSizeMeters.z);
                var modelNames = models.Select(Path.GetFileNameWithoutExtension).ToList();
                var preCategory = o.autoCategory ? SetupRules.Categorize(Words(req).Concat(modelNames), measured) : o.category;
                res.FileSizeMeters = measured;
                if (o.realWorldScale)
                {
                    var hint = importer != null ? UnitHints.ForImporter(importer) : UnitHints.ForGltf(Abs(modelPath));
                    var nameWords = new[] { req.Name }.Concat(modelNames);
                    var fit = SetupRules.FitScale(measuredMax, statedMax, preCategory, nameWords, hint);
                    res.ScaleFactor = fit.Factor;
                    res.ScaleNote = o.sizeOverrideMeters > 0 ? $"You set the largest side to {o.sizeOverrideMeters:0.###} m (×{fit.Factor:0.####})." : fit.Note;
                    res.Notes.Add(res.ScaleNote);
                    if (!fit.Plausible) res.Warnings.Add(fit.Note);
                    inst.transform.localScale = inst.transform.localScale * fit.Factor; // keeps the unit scale the model file carries
                }
                else res.ScaleNote = "Real-world scale is off: the file's own size is used.";

                // 3. Bottom pivot.
                var b = RendererBounds(root);
                if (o.bottomPivot)
                {
                    inst.transform.localPosition = new Vector3(-b.center.x, -b.min.y, -b.center.z);
                    res.Notes.Add("Pivot at the center of the bottom.");
                    b = RendererBounds(root);
                }
                res.SizeMeters = b.size;

                // The other LOD files sit where LOD0 sits, at the same scale (they share the file's origin and unit).
                List<GameObject> lodInstances = null;
                if (lodFiles != null)
                {
                    lodInstances = new List<GameObject>();
                    float factor = o.realWorldScale ? res.ScaleFactor : 1f;
                    foreach (string lodFile in lodFiles.Skip(1))
                    {
                        var lodModel = AssetDatabase.LoadAssetAtPath<GameObject>(lodFile);
                        if (lodModel == null) { res.Warnings.Add("Unity could not import " + lodFile + "; that LOD level is left out."); continue; }
                        var li = (GameObject)PrefabUtility.InstantiatePrefab(lodModel, root.transform);
                        li.transform.localPosition = inst.transform.localPosition;
                        li.transform.localScale = li.transform.localScale * factor;
                        lodInstances.Add(li);
                    }
                }

                // 4. Category, material words.
                var matNames = root.GetComponentsInChildren<Renderer>().SelectMany(r => r.sharedMaterials).Where(m => m != null).Select(m => m.name);
                var words = Words(req).Concat(matNames).Concat(modelNames).ToList();
                res.Category = o.autoCategory ? SetupRules.Categorize(words, res.SizeMeters) : o.category;
                res.Notes.Add($"Category {res.Category}" + (o.autoCategory ? " (from name, tags and size)." : " (chosen)."));

                // 5. Materials.
                AssignMaterials(root, sets, req, o, words, matFolder, gen, res);

                // 6. Geometry facts, from LOD0 only.
                var inFileLods = InFileLods(root);
                var higherLods = new HashSet<Renderer>(inFileLods.Count >= 2 ? inFileLods.Values.Skip(1).SelectMany(l => l) : Enumerable.Empty<Renderer>());
                if (lodInstances != null)
                    foreach (var li in lodInstances) higherLods.UnionWith(li.GetComponentsInChildren<Renderer>());
                var geo = Collect(root, higherLods);
                res.Triangles = geo.Triangles.Length / 3;
                bool closed = !geo.HasSkinned && MeshMath.IsClosed(geo.Vertices, geo.Triangles);
                float volume = closed ? (float)MeshMath.Volume(geo.Vertices, geo.Triangles) : 0f;

                // 7. Virtual geometry or LODs. Auto keeps a model's own LODs (LOD files, or _LOD1 objects in the file); Always uses
                // virtual geometry anyway.
                bool staticKind = res.Category == AssetCategory.Environment;
                bool authoredLods = (lodInstances != null && lodInstances.Count > 0) || inFileLods.Count >= 2;
                bool vgAuto = o.virtualGeometry == VirtualGeometryMode.Auto && staticKind && res.Triangles >= o.virtualGeometryMinTriangles;
                bool vg = !geo.HasSkinned && (o.virtualGeometry == VirtualGeometryMode.Always || (vgAuto && !authoredLods));
                if (vgAuto && authoredLods && !geo.HasSkinned)
                    res.Notes.Add("Virtual geometry (Auto) not used: the model has its own LODs, which are kept. Set Virtual geometry to Always to use it.");
                if (vg) vg = EnableVirtualGeometry(modelPath, res);
                res.VirtualGeometry = vg;
                if (lodInstances != null && lodInstances.Count > 0)
                {
                    if (!vg && o.lods)
                    {
                        var levels = new List<Renderer[]> { inst.GetComponentsInChildren<Renderer>() };
                        levels.AddRange(lodInstances.Select(li => li.GetComponentsInChildren<Renderer>()));
                        LodGroupFrom(root, levels, res.Category, res, $"LOD group from the {levels.Count} LOD files.");
                    }
                    else
                    {
                        foreach (var li in lodInstances) UnityEngine.Object.DestroyImmediate(li);
                        res.Notes.Add(vg ? "The LOD1+ files are not used: virtual geometry makes its own detail levels." : "The LOD1+ files are not used: LODs are off.");
                    }
                }
                else if (!vg && o.lods && !geo.HasSkinned && (res.Triangles >= o.lodMinTriangles || inFileLods.Count >= 2))
                    BuildLods(root, res.Category, name, meshFolder, res); // a model's own LODs are grouped whatever its size

                // 8. Colliders and mass.
                if (o.colliders != ColliderMode.None) AddColliders(root, geo, volume, res.Category, o, name, meshFolder, res);
                var mass = SetupRules.EstimateMass(volume, res.SizeMeters, words, res.Category);
                var info = root.AddComponent<AgesAssetInfo>();
                info.material = mass.Material;
                if (o.physics && !geo.HasSkinned && (res.Category == AssetCategory.Prop || res.Category == AssetCategory.Tool || res.Category == AssetCategory.Vehicle) && o.colliders != ColliderMode.None)
                {
                    var rb = root.AddComponent<Rigidbody>();
                    rb.mass = mass.Kg;
                    res.MassKg = mass.Kg;
                    res.Notes.Add($"Rigidbody {mass.Kg:0.##} kg. {mass.Note}");
                }
                if (res.Category == AssetCategory.Environment)
                    foreach (var t in root.GetComponentsInChildren<Transform>(true)) t.gameObject.isStatic = true;

                // 9. Info, tag, prefab.
                info.category = res.Category;
                info.source = req.SourceName;
                info.sourceAssetId = req.SourceAssetId;
                info.licenceRecordId = req.LicenceRecordId;
                info.sizeMeters = res.SizeMeters;
                info.fileSizeMeters = res.FileSizeMeters;
                info.importScale = res.ScaleFactor;
                info.scaleNote = res.ScaleNote;
                info.statedSizeMeters = o.realWorldScale ? o.sizeOverrideMeters : 0f;
                info.massKg = res.MassKg;
                CategoryTags.Ensure();
                root.tag = res.Category.ToString();

                string prefabPath = AssetDatabase.GenerateUniqueAssetPath(req.Folder + "/" + name + ".prefab");
                if (AssetDatabase.LoadAssetAtPath<GameObject>(req.Folder + "/" + name + ".prefab") != null) prefabPath = req.Folder + "/" + name + ".prefab"; // re-run replaces
                var prefab = PrefabUtility.SaveAsPrefabAsset(root, prefabPath, out bool success);
                if (!success || prefab == null) { res.Error = "The prefab could not be saved to " + prefabPath + "."; return; }
                res.MainAssetPath = prefabPath;
                res.Notes.Add("Prefab " + prefabPath);
                res.Ok = true;
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(root);
                // The collision and LOD meshes were copied; the model itself need not stay readable.
                if (importer != null && !readableBefore && importer.isReadable)
                {
                    importer.isReadable = false;
                    importer.SaveAndReimport();
                }
                AssetDatabase.SaveAssets();
            }
        }

        static void AssignMaterials(GameObject root, List<TextureSet> sets, SetupRequest req, AssetSetupOptions o, List<string> words, string matFolder, string gen, SetupResult res)
        {
            var made = new Dictionary<string, Material>();
            bool allTwoSided = o.forceTwoSided || (o.autoTwoSided && SetupRules.WantsTwoSided(words));
            foreach (var r in root.GetComponentsInChildren<Renderer>())
            {
                var src = r.sharedMaterials;
                var dst = new Material[src.Length];
                for (int i = 0; i < src.Length; i++)
                {
                    string srcName = src[i] != null ? src[i].name : r.name;
                    var set = TextureSets.Match(sets, srcName) ?? TextureSets.Match(sets, r.name) ?? (sets.Count > 0 ? sets[0] : null);
                    string key = set != null ? "set:" + set.Key : "mat:" + srcName;
                    if (!made.TryGetValue(key, out var mat))
                    {
                        string matName = AssetSources.SafeName(set != null ? (sets.Count == 1 ? req.Name : req.Name + "_" + set.Key) : req.Name + "_" + srcName);
                        bool two = allTwoSided || (o.autoTwoSided && set != null && set.Has(MapKind.Opacity));
                        mat = set != null
                            ? MaterialBuilder.FromSet(set, matName, matFolder, gen, o, two, res.Notes)
                            : MaterialBuilder.Convert(src[i], matName, matFolder, gen, o, two, res.Notes);
                        made[key] = mat;
                        if (two) res.Notes.Add($"{matName}: two-sided.");
                    }
                    dst[i] = mat;
                }
                r.sharedMaterials = dst;
            }
            res.Materials = made.Count;
            res.Notes.Add($"{made.Count} URP Lit material(s) assigned.");
        }

        // ---------------------------------------------------------------------------------------------- LODs

        static (float lod0, float lod1, float lod2) Thresholds(AssetCategory c) =>
            c == AssetCategory.Environment ? (0.5f, 0.2f, 0.08f) : c == AssetCategory.Vehicle ? (0.5f, 0.22f, 0.08f) : (0.4f, 0.15f, 0.05f);

        static void BuildLods(GameObject root, AssetCategory category, string name, string meshFolder, SetupResult res)
        {
            var (t0, t1, t2) = Thresholds(category);
            var lod0 = root.GetComponentsInChildren<MeshRenderer>().ToArray();

            // Models that already carry LODs (names ending _LOD0, _LOD1, ...) are used as they are.
            var byIndex = InFileLods(root);
            if (byIndex.Count >= 2)
            {
                LodGroupFrom(root, byIndex.Values.Select(l => l.ToArray()).ToList(), category, res, $"LOD group from the model's own {byIndex.Count} LODs.");
                return;
            }

            Directory.CreateDirectory(Abs(meshFolder));
            var levels = new[] { (ratio: 0.5f, label: "LOD1"), (ratio: 0.2f, label: "LOD2") };
            var lodRenderers = new List<Renderer[]> { lod0 };
            int baseTris = res.Triangles;
            foreach (var level in levels)
            {
                var container = new GameObject(level.label);
                container.transform.SetParent(root.transform, false);
                var made = new List<Renderer>();
                int tris = 0;
                foreach (var r in lod0)
                {
                    var mf = r.GetComponent<MeshFilter>();
                    if (mf == null || mf.sharedMesh == null) continue;
                    var simple = MeshSimplifier.Simplify(MeshSimplifier.Read(mf.sharedMesh), level.ratio);
                    var mesh = MeshSimplifier.ToMesh(simple, $"{name}_{mf.name}_{level.label}");
                    string path = AssetDatabase.GenerateUniqueAssetPath($"{meshFolder}/{mesh.name}.asset");
                    AssetDatabase.CreateAsset(mesh, path);
                    tris += simple.TriangleCount;
                    var go = new GameObject(mf.name + "_" + level.label);
                    go.transform.SetParent(container.transform, false);
                    go.transform.SetPositionAndRotation(mf.transform.position, mf.transform.rotation);
                    go.transform.localScale = mf.transform.lossyScale;
                    go.AddComponent<MeshFilter>().sharedMesh = mesh;
                    var mr = go.AddComponent<MeshRenderer>();
                    mr.sharedMaterials = r.sharedMaterials;
                    made.Add(mr);
                }
                lodRenderers.Add(made.ToArray());
                res.Notes.Add($"{level.label}: {tris} triangles (LOD0 {baseTris}).");
            }
            var lg = root.AddComponent<LODGroup>();
            float[] thresholds = { t0, t1, t2 };
            lg.SetLODs(lodRenderers.Select((l, i) => new LOD(thresholds[i], l)).ToArray());
            lg.RecalculateBounds();
            res.LodCount = lodRenderers.Count;
            res.Notes.Add($"LOD group with {res.LodCount} levels (clustered simplification).");
        }

        /// <summary>Mesh renderers whose names end in an LOD number (_LOD0, LOD1, lod 2), by that number.</summary>
        static SortedDictionary<int, List<Renderer>> InFileLods(GameObject root)
        {
            var byIndex = new SortedDictionary<int, List<Renderer>>();
            foreach (var r in root.GetComponentsInChildren<MeshRenderer>())
            {
                var m = Regex.Match(r.name, @"(?i)lod[_ ]?(\d)$");
                if (!m.Success) continue;
                int i = int.Parse(m.Groups[1].Value);
                if (!byIndex.TryGetValue(i, out var l)) byIndex[i] = l = new List<Renderer>();
                l.Add(r);
            }
            return byIndex;
        }

        static void LodGroupFrom(GameObject root, List<Renderer[]> levels, AssetCategory category, SetupResult res, string note)
        {
            var (t0, t1, t2) = Thresholds(category);
            float[] ths = { t0, t1, t2, 0.03f, 0.02f };
            var lg = root.AddComponent<LODGroup>();
            var lods = levels.Select((l, k) => new LOD(ths[Mathf.Min(k, ths.Length - 1)], l)).ToArray();
            lg.SetLODs(lods);
            lg.RecalculateBounds();
            res.LodCount = lods.Length;
            res.Notes.Add(note);
        }

        /// <summary>
        /// Separate model files that are the LOD levels of one model (name_LOD0.glb, name_LOD1.glb, name-lod2.fbx...), LOD0 first, or null
        /// when there are fewer than two. With several such sets the one with the most levels is used; a level found in two formats keeps
        /// the preferred format (FBX, then GLB, ...).
        /// </summary>
        public static List<string> LodFiles(IEnumerable<string> models)
        {
            var sets = new Dictionary<string, SortedDictionary<int, string>>();
            foreach (string m in models)
            {
                var match = Regex.Match(Path.GetFileNameWithoutExtension(m), @"^(.*?)[ _\-\.]?lod[ _\-]?(\d+)$", RegexOptions.IgnoreCase);
                if (!match.Success) continue;
                string key = (Path.GetDirectoryName(m) + "/" + match.Groups[1].Value).ToLowerInvariant();
                int level = int.Parse(match.Groups[2].Value);
                if (!sets.TryGetValue(key, out var levels)) sets[key] = levels = new SortedDictionary<int, string>();
                int Rank(string f) => Array.IndexOf(s_modelExt, Path.GetExtension(f).ToLowerInvariant());
                if (!levels.TryGetValue(level, out string had) || Rank(m) < Rank(had)) levels[level] = m;
            }
            var best = sets.Values.Where(l => l.Count >= 2).OrderByDescending(l => l.Count).ThenBy(l => l.Keys.First()).FirstOrDefault();
            return best?.Values.ToList();
        }

        static bool EnableVirtualGeometry(string modelPath, SetupResult res)
        {
            var type = Type.GetType("VirtualGeometry.EditorTools.VGImportFlag, VirtualGeometry.Editor");
            var method = type?.GetMethod("SetAndReimport", new[] { typeof(string), typeof(bool) });
            if (method == null) { res.Notes.Add("Virtual geometry is not installed: LODs used instead."); return false; }
            method.Invoke(null, new object[] { modelPath, true });
            res.Notes.Add("AGES virtual geometry turned on for " + Path.GetFileName(modelPath) + " (it builds its own detail levels, so no LODs).");
            return true;
        }

        // ---------------------------------------------------------------------------------------------- colliders

        static void AddColliders(GameObject root, Geometry geo, float volume, AssetCategory category, AssetSetupOptions o, string name, string meshFolder, SetupResult res)
        {
            var bounds = geo.Vertices.Length > 0 ? MeshMath.BoundsOf(geo.Vertices) : RendererBounds(root);
            float boxVolume = Mathf.Max(bounds.size.x * bounds.size.y * bounds.size.z, 1e-6f);
            float fill = volume > 0 ? Mathf.Clamp01(volume / boxVolume) : 0.5f;
            var mode = o.colliders;
            if (mode == ColliderMode.Auto)
            {
                if (geo.HasSkinned || category == AssetCategory.Character) mode = ColliderMode.Box; // handled as a capsule below
                else if (category == AssetCategory.Vehicle) mode = ColliderMode.Box;
                else if (category == AssetCategory.Environment) mode = fill >= 0.7f && bounds.size.magnitude < 8f ? ColliderMode.Box : ColliderMode.Mesh;
                else mode = fill >= 0.7f ? ColliderMode.Box : fill >= 0.45f ? ColliderMode.Convex : ColliderMode.Decompose;
            }

            if (category == AssetCategory.Character && o.colliders == ColliderMode.Auto)
            {
                var cap = root.AddComponent<CapsuleCollider>();
                cap.height = bounds.size.y;
                cap.radius = Mathf.Max(0.1f, Mathf.Min(bounds.size.x, bounds.size.z) * 0.5f);
                cap.center = bounds.center;
                res.Collider = "capsule";
                res.Notes.Add("Capsule collider for the character.");
                return;
            }

            switch (mode)
            {
                case ColliderMode.Box:
                    var box = root.AddComponent<BoxCollider>();
                    box.center = bounds.center;
                    box.size = bounds.size;
                    res.Collider = "box";
                    res.Notes.Add($"Box collider (fills {fill * 100:0}% of its box).");
                    break;
                case ColliderMode.Decompose:
                    var boxes = MeshMath.DecomposeToBoxes(geo.Vertices, geo.Triangles, o.maxColliderBoxes);
                    foreach (var bx in boxes)
                    {
                        var c = root.AddComponent<BoxCollider>();
                        c.center = bx.center;
                        c.size = bx.size;
                    }
                    res.Collider = "decomposed " + boxes.Count + " boxes";
                    res.Notes.Add($"Collider of {boxes.Count} boxes (the shape is concave, fills {fill * 100:0}% of its box).");
                    break;
                case ColliderMode.Convex:
                case ColliderMode.Mesh:
                    bool convex = mode == ColliderMode.Convex;
                    var data = new MeshSimplifier.Data { Vertices = geo.Vertices, Uv = null };
                    data.SubMeshes.Add(geo.Triangles);
                    int limit = convex ? 600 : 6000;
                    if (data.TriangleCount > limit) data = MeshSimplifier.Simplify(data, limit / (float)data.TriangleCount);
                    var mesh = MeshSimplifier.ToMesh(data, name + "_Collision");
                    Directory.CreateDirectory(Abs(meshFolder));
                    string path = AssetDatabase.GenerateUniqueAssetPath($"{meshFolder}/{mesh.name}.asset");
                    AssetDatabase.CreateAsset(mesh, path);
                    var mc = root.AddComponent<MeshCollider>();
                    mc.sharedMesh = mesh;
                    mc.convex = convex;
                    res.Collider = convex ? "convex mesh" : "mesh";
                    res.Notes.Add($"{(convex ? "Convex" : "Mesh")} collider from {data.TriangleCount} triangles.");
                    break;
            }
        }
    }

    /// <summary>The Unity tags used for asset categories.</summary>
    public static class CategoryTags
    {
        public static void Ensure()
        {
            foreach (string name in Enum.GetNames(typeof(AssetCategory)))
                if (!InternalEditorUtility.tags.Contains(name)) InternalEditorUtility.AddTag(name);
        }
    }
}
