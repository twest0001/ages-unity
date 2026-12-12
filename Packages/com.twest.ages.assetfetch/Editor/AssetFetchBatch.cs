// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using Ages.Credits.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>
    /// Batch entry points. <c>-executeMethod Ages.AssetFetch.EditorTools.AssetFetchBatch.RunLive</c> downloads a few CC0 assets from the
    /// real sources, sets them up and checks the result; <c>Audit</c> runs the editor audit for both tool packages.
    /// Each prints AGES-PASS / AGES-FAIL lines and exits 0 or 1 in batch mode.
    /// </summary>
    public static class AssetFetchBatch
    {
        public static void Audit()
        {
            bool ok = AgesEditorAudit.Print("com.twest.ages.credits");
            ok &= AgesEditorAudit.Print("com.twest.ages.assetfetch");
            Finish(ok);
        }

        public static void RunLive() => Finish(RunLiveChecks());

        /// <summary>The live checks without exiting: returns true when every check passed.</summary>
        public static bool RunLiveChecks()
        {
            bool ok = true;
            void Check(string name, bool pass, string detail = "")
            {
                Debug.Log((pass ? "AGES-PASS " : "AGES-FAIL ") + "assetfetch.live " + name + (detail.Length > 0 ? ": " + detail : ""));
                ok &= pass;
            }
            var opts = new AssetSetupOptions();
            var fetch = new FetchOptions { Resolution = "1k" };
            var ph = AssetSources.PolyHaven;

            try
            {
                // 1. Poly Haven models.
                foreach (string id in new[] { "wooden_crate_01", "Barrel_01", "ArmChair_01" })
                {
                    var found = ph.Search(new SearchQuery { Text = id, Kind = AssetKind.Model }, CancellationToken.None).GetAwaiter().GetResult();
                    var asset = found.Items.FirstOrDefault(a => a.Id == id);
                    Check("polyhaven search " + id, asset != null, found.Error);
                    if (asset == null) continue;
                    var o = AssetImportService.ImportBlocking(ph, asset, fetch, opts);
                    Check("polyhaven import " + id, o.Ok, o.Message);
                    if (!o.Ok) continue;
                    foreach (string n in o.Setup.Notes) Debug.Log("    " + n);
                    var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(o.Setup.MainAssetPath);
                    var info = prefab.GetComponent<AgesAssetInfo>();
                    var size = o.Setup.SizeMeters;
                    Check(id + " real size", Mathf.Abs(Mathf.Max(size.x, size.y, size.z) - Mathf.Max(asset.SizeMeters.x, asset.SizeMeters.y, asset.SizeMeters.z)) < 0.05f * Mathf.Max(asset.SizeMeters.x, asset.SizeMeters.y, asset.SizeMeters.z),
                        $"{size} vs {asset.SizeMeters}");
                    var bounds = BoundsOf(prefab);
                    Check(id + " bottom pivot", Mathf.Abs(bounds.min.y) < 0.01f, "min y " + bounds.min.y);
                    var mat = prefab.GetComponentInChildren<Renderer>().sharedMaterial;
                    Check(id + " URP Lit with maps", mat != null && mat.shader.name == MaterialBuilder.LitShader && mat.GetTexture("_BaseMap") != null, mat != null ? mat.shader.name : "no material");
                    Check(id + " collider", prefab.GetComponent<Collider>() != null, o.Setup.Collider);
                    Check(id + " info and tag", info != null && prefab.CompareTag(info.category.ToString()), info != null ? info.category.ToString() : "no info");
                    Check(id + " license record", LicenceStore.FindForAsset(o.Setup.MainAssetPath)?.licenceId == "CC0-1.0");
                }

                // 2. ambientCG material.
                var acg = AssetSources.AmbientCg;
                var mats = acg.Search(new SearchQuery { Text = "Planks040", Kind = AssetKind.Material, PageSize = 5 }, CancellationToken.None).GetAwaiter().GetResult();
                var plank = mats.Items.FirstOrDefault(a => a.Id == "Planks040");
                Check("ambientcg search", plank != null, mats.Error);
                if (plank != null)
                {
                    var o = AssetImportService.ImportBlocking(acg, plank, fetch, opts);
                    Check("ambientcg import", o.Ok, o.Message);
                    if (o.Ok)
                    {
                        foreach (string n in o.Setup.Notes) Debug.Log("    " + n);
                        var mat = AssetDatabase.LoadAssetAtPath<Material>(o.Setup.MainAssetPath);
                        Check("ambientcg material maps", mat != null && mat.GetTexture("_BaseMap") != null && mat.GetTexture("_BumpMap") != null && mat.GetTexture("_MetallicGlossMap") != null);
                    }
                }

                // 3. Poly Haven HDRI.
                var hd = ph.Search(new SearchQuery { Text = "kloofendal", Kind = AssetKind.Hdri }, CancellationToken.None).GetAwaiter().GetResult();
                if (hd.Items.Count > 0)
                {
                    var o = AssetImportService.ImportBlocking(ph, hd.Items[0], fetch, opts);
                    Check("polyhaven hdri " + hd.Items[0].Id, o.Ok, o.Message);
                }

                // 3b. glTF: a Poly Haven glTF, and CC0 GLB models from the Khronos glTF sample assets (the format Sketchfab delivers).
                var gltfFetch = new FetchOptions { Resolution = "1k", PreferGltf = true };
                var stool = ph.Search(new SearchQuery { Text = "wooden_stool_01", Kind = AssetKind.Model }, CancellationToken.None).GetAwaiter().GetResult().Items.FirstOrDefault(a => a.Id == "wooden_stool_01");
                Check("polyhaven gltf search", stool != null);
                if (stool != null)
                {
                    var o = AssetImportService.ImportBlocking(ph, stool, gltfFetch, opts);
                    Check("polyhaven gltf import", o.Ok, o.Message);
                    if (o.Ok) CheckGltfPrefab("polyhaven gltf", o, Check);
                }
                foreach (string model in new[] { "WaterBottle", "BoomBox", "Lantern" })
                {
                    var asset = new RemoteAsset
                    {
                        SourceId = "Khronos glTF Sample Assets", Id = model, Name = model, Kind = AssetKind.Model, Author = "Khronos Group and contributors",
                        PageUrl = "https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/" + model, LicenceId = LicenceCatalog.Cc0, LicenceLabel = "CC0-1.0",
                    };
                    string folder = AssetImportService.FolderFor(asset);
                    string dest = Path.Combine(LicenceStore.ProjectRoot, folder, AssetAutoSetup.SourceDir, model + ".glb");
                    Directory.CreateDirectory(Path.GetDirectoryName(dest));
                    AgesHttp.Current.Download($"https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models/{model}/glTF-Binary/{model}.glb", dest, null, null, CancellationToken.None).GetAwaiter().GetResult();
                    var o = AssetImportService.Finish(null, asset, folder, new FetchResult { Ok = true, Asset = asset }, opts);
                    Check("glb import " + model, o.Ok, o.Message);
                    if (o.Ok) { foreach (string n in o.Setup.Notes) Debug.Log("    " + n); CheckGltfPrefab("glb " + model, o, Check); if (model == "Lantern") Check("glb Lantern scale found automatically", Mathf.Max(o.Setup.SizeMeters.x, o.Setup.SizeMeters.y, o.Setup.SizeMeters.z) < 1f && o.Setup.ScaleFactor < 0.5f, o.Setup.ScaleNote); }
                }

                // 4. Sketchfab: search works without an account; the download is skipped without a token.
                var sf = AssetSources.Sketchfab;
                var sfFound = sf.Search(new SearchQuery { Text = "crate", Kind = AssetKind.Model, PageSize = 3, LicenceFilter = "cc0" }, CancellationToken.None).GetAwaiter().GetResult();
                Check("sketchfab search", sfFound.Items.Count > 0 && sfFound.Items.All(a => a.LicenceId == "CC0-1.0"), sfFound.Error);
                if (sfFound.Items.Count > 0)
                {
                    TokenStore.PrefixOverride = "AGES.AssetFetch.BatchNoToken.";
                    TokenStore.Clear("sketchfab");
                    var o = AssetImportService.ImportBlocking(sf, sfFound.Items[0], fetch, opts);
                    Check("sketchfab skipped without token", o.Skipped && !o.Ok, o.Message);
                    TokenStore.PrefixOverride = null;
                }

                // 5. Licences and credits.
                var problems = LicenceChecker.CheckProject();
                foreach (var p in problems) Debug.Log("    " + LicenceChecker.Describe(p));
                Check("no license errors", problems.All(p => p.Severity != AgesSeverity.Error));
                string credits = File.Exists("CREDITS.md") ? File.ReadAllText("CREDITS.md") : "";
                Check("CREDITS.md written", credits.Contains("Wooden") || credits.Contains("wooden"), "see CREDITS.md");
                Check("in-game credits text", AssetDatabase.LoadAssetAtPath<TextAsset>(LicenceStore.Folder + "/" + CreditsGenerator.InGameName) != null);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Check("no exception", false, e.Message);
            }
            return ok;
        }

        static void CheckGltfPrefab(string label, ImportOutcome o, Action<string, bool, string> check)
        {
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(o.Setup.MainAssetPath);
            var mat = prefab.GetComponentInChildren<Renderer>().sharedMaterial;
            check(label + " URP Lit", mat != null && mat.shader.name == MaterialBuilder.LitShader, mat != null ? mat.shader.name : "no material");
            check(label + " color map", mat != null && mat.GetTexture("_BaseMap") != null, "");
            var b = BoundsOf(prefab);
            check(label + " bottom pivot", Mathf.Abs(b.min.y) < 0.01f, "size " + b.size.ToString("F2"));
            check(label + " collider and info", prefab.GetComponent<Collider>() != null && prefab.GetComponent<AgesAssetInfo>() != null, o.Setup.Collider);
            check(label + " license record", o.Record != null && o.Record.licenceId == LicenceCatalog.Cc0, "");
        }

        static Bounds BoundsOf(GameObject prefab)
        {
            var go = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                Bounds? b = null;
                foreach (var r in go.GetComponentsInChildren<Renderer>())
                {
                    if (b == null) b = r.bounds; else { var bb = b.Value; bb.Encapsulate(r.bounds); b = bb; }
                }
                return b ?? new Bounds();
            }
            finally { UnityEngine.Object.DestroyImmediate(go); }
        }

        static void Finish(bool ok)
        {
            Debug.Log(ok ? "AGES-PASS assetfetch batch" : "AGES-FAIL assetfetch batch");
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }
    }
}
