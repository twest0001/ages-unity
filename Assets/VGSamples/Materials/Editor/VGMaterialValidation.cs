// Batch-mode check of virtual-geometry materials (needs graphics):
//   -executeMethod VirtualGeometry.Raster.VGMaterialValidation.Run   (without -quit)
// Against URP Lit with the same meshes and textures:
//   1. masked foliage: alpha-tested cards in the software and hardware rasterisers and in the shadow caster;
//   2. multi-material trim sheet: a two-material pyramid at a coarse LOD keeps each face's UVs and material;
//   3. normal and mask maps: a brick wall with normal, occlusion and smoothness maps (stored and derived tangents).
// Captures go to Assets/VGSamples/Materials/Captures.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using VirtualGeometry.EditorTools;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.Raster
{
    public static class VGMaterialValidation
    {
        const string Folder = "Assets/VGSamples/Materials";
        const int W = 1280, H = 720;
        static int s_Failures, s_Errors;
        static readonly List<UnityEngine.Object> s_Owned = new List<UnityEngine.Object>();
        static readonly Color Sky = new Color(0.25f, 0.4f, 0.75f);

        public static void Run()
        {
            s_Failures = s_Errors = 0;
            Application.logMessageReceived += OnLog;
            ShaderUtil.allowAsyncCompilation = false;
            try { Test(); }
            catch (Exception e) { Debug.LogException(e); s_Failures++; }
            finally { Application.logMessageReceived -= OnLog; }
            Debug.Log($"VG-RESULT VGMaterialValidation failures={s_Failures}");
            VGValidationExit.Exit("VGMaterialValidation", s_Failures == 0 ? 0 : 1);
        }

        static void OnLog(string message, string stack, LogType type)
        {
            if (stack.Contains("UnityEditor.Search")) return;
            if ((type == LogType.Error || type == LogType.Exception || type == LogType.Assert) && !message.StartsWith("VG-FAIL")) s_Errors++;
        }

        static void Check(bool ok, string text)
        {
            if (ok) Debug.Log("VG-PASS " + text);
            else { s_Failures++; Debug.LogError("VG-FAIL " + text); }
        }

        static T Own<T>(T o) where T : UnityEngine.Object { s_Owned.Add(o); return o; }

        static Color[] Render(Camera camera, RenderTexture rt)
        {
            RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
            var request = AsyncGPUReadback.Request(rt, 0, TextureFormat.RGBAFloat);
            request.WaitForCompletion();
            return request.GetData<Color>().ToArray();
        }

        // Warm-up renders (shader variants, history), then the measured one.
        static Color[] Shot(Camera camera, RenderTexture rt)
        {
            Render(camera, rt);
            Render(camera, rt);
            return Render(camera, rt);
        }

        static void Save(Camera camera, string name)
        {
            var rt = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
            var previous = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(W, H, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, W, H), 0, 0);
            RenderTexture.active = previous;
            File.WriteAllBytes($"{Folder}/Captures/{name}.png", tex.EncodeToPNG());
            UnityEngine.Object.DestroyImmediate(tex);
            rt.Release();
        }

        static Material Lit(Color color, float smoothness)
        {
            var m = Own(new Material(Shader.Find("Universal Render Pipeline/Lit")));
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        static float Luminance(Color c) => 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
        static bool IsSky(Color c) => Mathf.Abs(c.r - Sky.linear.r) + Mathf.Abs(c.g - Sky.linear.g) + Mathf.Abs(c.b - Sky.linear.b) < 0.02f;
        static float MaxDiff(Color a, Color b) => Mathf.Max(Mathf.Abs(a.r - b.r), Mathf.Abs(a.g - b.g), Mathf.Abs(a.b - b.b));

        static void Test()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Directory.CreateDirectory(Folder + "/Captures");
            Debug.Log($"VG-INFO device {SystemInfo.graphicsDeviceName} ({SystemInfo.graphicsDeviceType})");
            var feature = AssetDatabase.LoadAssetAtPath<ScriptableRendererData>("Assets/Settings/VG_URP_Renderer.asset")
                .rendererFeatures.OfType<VirtualGeometryRendererFeature>().First();
            var settings = feature.settings;
            var saved = (settings.lodThresholdPx, settings.forceStubCulling, settings.debugView, feature.castShadows);
            settings.lodThresholdPx = 1f;
            settings.forceStubCulling = false;
            settings.debugView = VGDebugView.None;
            feature.castShadows = true;

            var camera = new GameObject("Main Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Sky;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 400f;
            camera.fieldOfView = 55f;
            var light = new GameObject("Sun").AddComponent<Light>();
            light.type = LightType.Directional;
            light.shadows = LightShadows.Hard;
            light.intensity = 1.3f;
            light.transform.rotation = Quaternion.Euler(50f, -30f, 0f);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.3f, 0.33f, 0.4f);
            DynamicGI.UpdateEnvironment();
            var rt = new RenderTexture(W, H, 24, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            try
            {
                Masked(camera, rt, light);
                Clear();
                MultiMaterial(camera, rt, settings);
                Clear();
                light.shadows = LightShadows.None;
                light.transform.rotation = Quaternion.Euler(20f, -62f, 0f); // grazing: the normal map's relief shows
                NormalMaps(camera, rt);
            }
            finally
            {
                (settings.lodThresholdPx, settings.forceStubCulling, settings.debugView, feature.castShadows) = saved;
                Clear();
                rt.Release();
                foreach (var o in s_Owned) if (o != null) UnityEngine.Object.DestroyImmediate(o);
                s_Owned.Clear();
            }
            Check(s_Errors == 0, $"{s_Errors} errors logged");
            AssetDatabase.Refresh(); // import the captures (their .meta files)
        }

        static void Clear()
        {
            VGScene.RemoveAllInstances();
            VGScene.Enabled = true;
            VGGpuRaster.BaseMaps = VGGpuRaster.NormalMaps = VGGpuRaster.MaskMaps = null;
            foreach (var r in UnityEngine.Object.FindObjectsByType<MeshRenderer>()) UnityEngine.Object.DestroyImmediate(r.gameObject);
        }

        static MeshRenderer Reference(string name, Mesh mesh, params Material[] materials)
        {
            var go = new GameObject(name);
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            var r = go.AddComponent<MeshRenderer>();
            r.sharedMaterials = materials;
            return r;
        }

        // ---------------------------------------------------------------- 1. masked foliage

        static void Masked(Camera camera, RenderTexture rt, Light light)
        {
            const float cutoff = 0.5f;
            var leaf = Own(VGMaterialTestMeshes.LeafTexture(256, cutoff));
            var cards = Own(VGMaterialTestMeshes.CrossedCards(1500, 16f, 0.5f, 11));
            var asset = Own(VGMeshBuilder.Build(cards, new VGBuildSettings { masked = true }));
            Debug.Log($"VG-INFO masked cards: {asset.SourceTriangleCount} tris, {asset.clusters.Length} clusters, {asset.lodLevelCount} levels");

            var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
            ground.transform.localScale = new Vector3(4f, 1f, 4f);
            ground.GetComponent<MeshRenderer>().sharedMaterial = Lit(new Color(0.55f, 0.55f, 0.55f), 0.1f);

            var refMaterial = Lit(Color.white, 0.2f);
            refMaterial.SetTexture("_BaseMap", leaf);
            refMaterial.SetFloat("_AlphaClip", 1f);
            refMaterial.SetFloat("_Cutoff", cutoff);
            refMaterial.EnableKeyword("_ALPHATEST_ON");
            refMaterial.SetFloat("_Cull", (float)CullMode.Off);
            refMaterial.doubleSidedGI = true;
            var reference = Reference("reference cards", cards, refMaterial);
            reference.shadowCastingMode = ShadowCastingMode.On;

            VGGpuRaster.BaseMaps = Own(VGMaterialTestMeshes.ToArray(leaf, false));
            var clip = VGMaterial.FromUrpLit(refMaterial, 0);
            Check(clip.AlphaClip && clip.TwoSided && Mathf.Abs(clip.AlphaCutoff - cutoff) <= 0.5f / 255f + 1e-6f,
                $"FromUrpLit: alpha clip {clip.AlphaClip}, cutoff {clip.AlphaCutoff}, two-sided {clip.TwoSided}");
            var noClip = clip;
            noClip.AlphaClip = false;
            int handle = VGScene.AddInstance(asset, Matrix4x4.identity, new[] { clip });

            // mode 0: URP reference, 1: VG masked, 2: VG with the alpha test off (the old look: whole cards), 3: empty (ground only)
            void Mode(int mode)
            {
                VGScene.Enabled = mode == 1 || mode == 2;
                reference.enabled = mode == 0;
                VGScene.SetMaterials(handle, new[] { mode == 2 ? noClip : clip });
            }
            string[] names = { "reference", "vg", "vg_noclip", "empty" };

            foreach (var (view, pos, target) in new[] { ("near", new Vector3(0f, 1.6f, -9f), new Vector3(0f, 0.8f, 0f)), ("far", new Vector3(0f, 14f, -85f), new Vector3(0f, 0.5f, 0f)) })
            {
                camera.transform.position = pos;
                camera.transform.LookAt(target);
                // Coverage from unshadowed shots: a card pixel differs from the empty frame there. (URP Lit lights the back
                // of a two-sided card with its front normal, VG turns it to the viewer, so colour says nothing about coverage.)
                // Shadows from shadowed shots: ground the cards do not cover that is clearly darker than in the empty frame.
                var flat = new Color[4][];
                var lit = new Color[4][];
                var stats = new VGRasterStats[4];
                for (int mode = 0; mode < 4; mode++)
                {
                    Mode(mode);
                    light.shadows = LightShadows.None;
                    flat[mode] = Shot(camera, rt);
                    light.shadows = LightShadows.Hard;
                    lit[mode] = Shot(camera, rt);
                    AsyncGPUReadback.WaitAllRequests();
                    stats[mode] = VGGpuRaster.Stats;
                    if (mode < 3) Save(camera, $"masked_{view}_{names[mode]}");
                }

                bool Card(int mode, int i) => MaxDiff(flat[mode][i], flat[3][i]) > 0.03f;
                int[] cardPx = new int[3], shadow = new int[3], groundPx = new int[3];
                int mismatch = 0, union = 0;
                for (int i = 0; i < flat[3].Length; i++)
                {
                    bool onGround = !IsSky(flat[3][i]);
                    for (int mode = 0; mode < 3; mode++)
                    {
                        if (Card(mode, i)) { cardPx[mode]++; continue; }
                        if (!onGround) continue;
                        groundPx[mode]++;
                        if (Luminance(lit[mode][i]) < 0.6f * Luminance(lit[3][i])) shadow[mode]++;
                    }
                    bool a = Card(0, i), b = Card(1, i);
                    if (a || b) union++;
                    if (a != b) mismatch++;
                }
                float coverage = cardPx[1] / (float)Mathf.Max(1, cardPx[0]);
                float opaque = cardPx[2] / (float)Mathf.Max(1, cardPx[0]);
                float lo = view == "near" ? 0.85f : 0.75f, hi = view == "near" ? 1.15f : 1.25f;
                Debug.Log($"VG-INFO masked {view}: card px reference {cardPx[0]}, VG {cardPx[1]}, VG no clip {cardPx[2]}; shadowed ground px {shadow[0]}/{groundPx[0]}, {shadow[1]}/{groundPx[1]}, {shadow[2]}/{groundPx[2]}; " +
                          $"VG raster SW/HW tris {stats[1].SwTriangles}/{stats[1].HwTriangles}");
                Check(coverage >= lo && coverage <= hi && opaque > 1.4f,
                    $"masked {view}: VG leaf coverage {coverage:F3} of URP alpha-clip reference (allowed {lo}..{hi}); alpha test off {opaque:F2}x (whole cards)");
                if (view == "near")
                {
                    float m = mismatch / (float)Mathf.Max(1, union);
                    Check(m < 0.25f, $"masked near: leaf pixels differing from the reference {m:P1} of their union");
                    // Shadowed fraction of the ground each mode leaves visible: VG's cluster caster against URP's caster.
                    float Shadowed(int mode) => shadow[mode] / (float)Mathf.Max(1, groundPx[mode]);
                    float s = Shadowed(1) / Mathf.Max(1e-6f, Shadowed(0)), sOff = Shadowed(2) / Mathf.Max(1e-6f, Shadowed(0));
                    Check(shadow[0] > 2000 && s > 0.75f && s < 1.3f && sOff > 1.25f,
                        $"masked near shadows: shadowed ground {Shadowed(1):P1} with VG, {Shadowed(0):P1} reference ({s:F2}x); alpha test off {Shadowed(2):P1} ({sOff:F2}x, card-shaped shadows)");
                    Check(stats[1].HwTriangles > 0, $"masked near: hardware raster drew {stats[1].HwTriangles} tris");
                }
                else Check(stats[1].SwTriangles > 0, $"masked far: software raster drew {stats[1].SwTriangles} tris");
            }
            light.shadows = LightShadows.Hard;
        }

        // ---------------------------------------------------------------- 2. multi-material trim sheet

        static void MultiMaterial(Camera camera, RenderTexture rt, VGSettings settings)
        {
            // The trim-sheet pyramid (two materials, a coarse cut), and a two-material grid with an island per quad: the
            // case where the old seam crossing smears (the default build keeps it whole: every vertex is a UV seam).
            var pyramid = Own(VGMaterialTestMeshes.TrimPyramid(5, 3, out var pyramidAtlas));
            MultiMaterialCase(camera, rt, settings, "multimaterial", pyramid, pyramidAtlas, new Vector3(9f, 7f, -15f), new Vector3(0f, 2f, 0f), true);
            Clear();
            var grid = Own(VGMaterialTestMeshes.PerFaceUvGrid(24, out var gridAtlas, true));
            MultiMaterialCase(camera, rt, settings, "multimaterial_grid", grid, gridAtlas, new Vector3(0f, 7f, -10f), Vector3.zero, false);
        }

        static void MultiMaterialCase(Camera camera, RenderTexture rt, VGSettings settings, string name, Mesh pyramid,
            VGMaterialTestMeshes.Atlas atlas, Vector3 eye, Vector3 target, bool expectCoarseCut)
        {
            var mossIslands = new HashSet<int>();
            var uvs = pyramid.uv;
            int islands = 0;
            foreach (int i in pyramid.GetTriangles(1)) mossIslands.Add(atlas.Island(uvs[i]));
            foreach (var uv in uvs) islands = Mathf.Max(islands, atlas.Island(uv) + 1);
            var tex = Own(VGMaterialTestMeshes.TrimAtlasTexture(atlas, 512, mossIslands.Contains, islands));
            var fixedAsset = Own(VGMeshBuilder.Build(pyramid));
            var oldAsset = Own(VGMeshBuilder.Build(pyramid, new VGBuildSettings { collapseUvSeams = true }));

            var mossTint = new Color(0.85f, 1f, 0.85f);
            var stone = Lit(Color.white, 0.2f);
            stone.SetTexture("_BaseMap", tex);
            var moss = Lit(mossTint, 0.2f);
            moss.SetTexture("_BaseMap", tex);
            var reference = Reference("reference pyramid", pyramid, stone, moss);
            VGGpuRaster.BaseMaps = Own(VGMaterialTestMeshes.ToArray(tex, false));
            var materials = new[] { VGMaterial.FromUrpLit(stone, 0), VGMaterial.FromUrpLit(moss, 0) };

            camera.transform.position = eye;
            camera.transform.LookAt(target);

            // The coarsest threshold that still shows the pyramid large: half or fewer of LOD 0's triangles in the cut.
            float lodScale = VGLodMath.LodScale(camera.projectionMatrix, H);
            (int tris, int maxLevel) Cut(VGMeshAsset a, float threshold)
            {
                int t = 0, level = 0;
                var inst = VGLodMath.MakeInstance(Matrix4x4.identity, a.bounds, 0, (uint)a.clusters.Length, 0, 0);
                foreach (var c in a.clusters)
                    if (VGLodMath.IsClusterSelected(c, inst, camera.transform.position, camera.nearClipPlane, lodScale, threshold))
                    { t += c.TriangleCount; level = Mathf.Max(level, c.LodLevel); }
                return (t, level);
            }
            float chosen = 1f;
            foreach (float threshold in new[] { 2f, 4f, 8f, 16f, 32f, 64f })
            {
                chosen = threshold;
                if (Cut(fixedAsset, threshold).tris <= fixedAsset.SourceTriangleCount / 2) break;
            }
            settings.lodThresholdPx = chosen;
            var fixedCut = Cut(fixedAsset, chosen);
            var oldCut = Cut(oldAsset, chosen);
            Debug.Log($"VG-INFO {name}: {fixedAsset.SourceTriangleCount} tris, {fixedAsset.lodLevelCount} levels (old build {oldAsset.lodLevelCount}); " +
                      $"threshold {chosen} px: cut {fixedCut.tris} tris up to level {fixedCut.maxLevel} (old build {oldCut.tris} tris, level {oldCut.maxLevel})");

            VGScene.Enabled = false;
            reference.enabled = true;
            var refImage = Shot(camera, rt);
            Save(camera, name + "_reference");
            reference.enabled = false;
            VGScene.Enabled = true;
            int handle = VGScene.AddInstance(fixedAsset, Matrix4x4.identity, materials);
            var fixedImage = Shot(camera, rt);
            Save(camera, name + "_vg");
            VGScene.RemoveInstance(handle);
            handle = VGScene.AddInstance(oldAsset, Matrix4x4.identity, materials);
            var oldImage = Shot(camera, rt);
            Save(camera, name + "_vg_old_seam_crossing");
            VGScene.RemoveInstance(handle);
            settings.lodThresholdPx = 1f;

            static bool Orange(Color c) => c.r > 0.15f && c.g < 0.4f * c.r && c.b < 0.15f * c.r;
            int pixels = 0, refOrange = 0, fixedOrange = 0, oldOrange = 0;
            double fixedDiff = 0, oldDiff = 0;
            for (int i = 0; i < refImage.Length; i++)
            {
                if (IsSky(refImage[i]) && IsSky(fixedImage[i])) continue;
                pixels++;
                if (Orange(refImage[i])) refOrange++;
                if (Orange(fixedImage[i])) fixedOrange++;
                if (Orange(oldImage[i])) oldOrange++;
                fixedDiff += MaxDiff(fixedImage[i], refImage[i]);
                oldDiff += MaxDiff(oldImage[i], refImage[i]);
            }
            fixedDiff /= Mathf.Max(1, pixels);
            oldDiff /= Mathf.Max(1, pixels);
            float Frac(int n) => n / (float)Mathf.Max(1, pixels);
            Debug.Log($"VG-INFO {name}: {pixels} px; orange (between-island) px reference {Frac(refOrange):P2}, VG {Frac(fixedOrange):P2}, old seam crossing {Frac(oldOrange):P2}; " +
                      $"mean colour difference VG {fixedDiff:F4}, old {oldDiff:F4}");
            if (expectCoarseCut)
                Check(fixedCut.tris <= fixedAsset.SourceTriangleCount / 2 && fixedCut.maxLevel >= 1,
                $"{name}: the capture uses a coarse cut ({fixedCut.tris}/{fixedAsset.SourceTriangleCount} tris, level {fixedCut.maxLevel})");
            Check(Frac(fixedOrange) <= Frac(refOrange) * 1.5f + 0.002f && fixedDiff < 0.06,
                $"{name}: every face keeps its UV island and material at a coarse LOD: orange px {Frac(fixedOrange):P2} (reference {Frac(refOrange):P2}), mean difference {fixedDiff:F4}");
        }

        // ---------------------------------------------------------------- 3. normal and mask maps

        static void NormalMaps(Camera camera, RenderTexture rt)
        {
            var (albedo, normal, mask) = VGMaterialTestMeshes.BrickMaps(256);
            Own(albedo); Own(normal); Own(mask);
            var wall = Own(VGMaterialTestMeshes.Wall(48, 4f, 3f));
            var stored = Own(VGMeshBuilder.Build(wall));
            var derived = Own(VGMeshBuilder.Build(wall, new VGBuildSettings { tangents = false }));

            var lit = Lit(Color.white, 1f);
            lit.SetTexture("_BaseMap", albedo);
            lit.SetTextureScale("_BaseMap", new Vector2(2f, 2f));
            lit.SetTexture("_BumpMap", normal);
            lit.SetFloat("_BumpScale", 1f);
            lit.EnableKeyword("_NORMALMAP");
            lit.SetTexture("_MetallicGlossMap", mask);
            lit.EnableKeyword("_METALLICSPECGLOSSMAP");
            lit.SetTexture("_OcclusionMap", mask);
            lit.SetFloat("_OcclusionStrength", 1f);
            lit.EnableKeyword("_OCCLUSIONMAP");
            var reference = Reference("reference wall", wall, lit);
            reference.shadowCastingMode = ShadowCastingMode.Off;

            VGGpuRaster.BaseMaps = Own(VGMaterialTestMeshes.ToArray(albedo, false));
            VGGpuRaster.NormalMaps = Own(VGMaterialTestMeshes.ToArray(normal, true));
            VGGpuRaster.MaskMaps = Own(VGMaterialTestMeshes.ToArray(mask, true));
            var full = VGMaterial.FromUrpLit(lit, 0, 0, 0);
            var flat = full;
            flat.normalMapSlice = flat.maskMapSlice = VGConstants.InvalidIndex;
            Check(full.uvScaleOffset == new Vector4(2f, 2f, 0f, 0f) && Mathf.Approximately(full.smoothness, 1f),
                $"FromUrpLit: tiling {full.uvScaleOffset}, smoothness {full.smoothness}");

            camera.transform.position = new Vector3(0f, 1.5f, -4.2f);
            camera.transform.LookAt(new Vector3(0f, 1.5f, 0f));

            VGScene.Enabled = false;
            reference.enabled = true;
            var refImage = Shot(camera, rt);
            Save(camera, "normalmap_reference");
            reference.enabled = false;
            VGScene.Enabled = true;

            Color[] Vg(VGMeshAsset a, VGMaterial m, string name)
            {
                int h = VGScene.AddInstance(a, Matrix4x4.identity, new[] { m });
                var image = Shot(camera, rt);
                Save(camera, name);
                VGScene.RemoveInstance(h);
                return image;
            }
            var storedImage = Vg(stored, full, "normalmap_vg");
            var derivedImage = Vg(derived, full, "normalmap_vg_derived_tangents");
            var flatImage = Vg(stored, flat, "normalmap_vg_without_maps");

            (double mean, float bad) Compare(Color[] image)
            {
                double sum = 0;
                int n = 0, over = 0;
                for (int i = 0; i < image.Length; i++)
                {
                    if (IsSky(refImage[i])) continue;
                    float d = MaxDiff(image[i], refImage[i]);
                    sum += d;
                    if (d > 0.1f) over++;
                    n++;
                }
                return (sum / Mathf.Max(1, n), over / (float)Mathf.Max(1, n));
            }
            var s = Compare(storedImage);
            var d = Compare(derivedImage);
            var f = Compare(flatImage);
            Debug.Log($"VG-INFO normal maps vs URP Lit: stored tangents mean {s.mean:F4} ({s.bad:P2} px > 0.1), derived tangents {d.mean:F4} ({d.bad:P2}), without maps {f.mean:F4} ({f.bad:P2})");
            Check(s.mean < 0.025 && s.bad < 0.03, $"normal + mask maps, stored tangents: mean difference to URP Lit {s.mean:F4}, {s.bad:P2} px over 0.1");
            Check(d.mean < 0.035 && d.bad < 0.05, $"normal + mask maps, tangents derived per triangle: mean difference {d.mean:F4}, {d.bad:P2} px over 0.1");
            Check(f.mean > 0.02 && f.mean > 2.0 * s.mean, $"the maps matter: without them the difference is {f.mean:F4} ({f.mean / Math.Max(1e-6, s.mean):F1}x)");
        }
    }
}
