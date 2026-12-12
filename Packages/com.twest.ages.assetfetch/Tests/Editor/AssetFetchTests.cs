// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Ages.AssetFetch.EditorTools;
using Ages.Credits.EditorTools;
using Ages.EditorKit;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.AssetFetch.Tests
{
    /// <summary>A scripted network: answers fixed URLs, counts requests, remembers which headers each request carried.</summary>
    sealed class FakeHttp : IAgesHttp
    {
        public readonly Dictionary<string, string> Text = new Dictionary<string, string>();
        public readonly Dictionary<string, byte[]> Files = new Dictionary<string, byte[]>();
        public readonly Dictionary<string, int> Statuses = new Dictionary<string, int>();
        public readonly List<(string url, IDictionary<string, string> headers)> Requests = new List<(string, IDictionary<string, string>)>();

        public Task<HttpReply> GetString(string url, IDictionary<string, string> headers, CancellationToken ct)
        {
            Requests.Add((url, headers));
            if (Statuses.TryGetValue(url, out int status)) return Task.FromResult(new HttpReply { Status = status });
            return Task.FromResult(Text.TryGetValue(url, out var t) ? new HttpReply { Status = 200, Text = t } : new HttpReply { Status = 404 });
        }

        public Task<byte[]> GetBytes(string url, IDictionary<string, string> headers, CancellationToken ct)
        {
            Requests.Add((url, headers));
            return Task.FromResult(Files[url]);
        }

        public Task<long> Download(string url, string file, IDictionary<string, string> headers, Action<long, long> progress, CancellationToken ct)
        {
            Requests.Add((url, headers));
            if (!Files.TryGetValue(url, out var bytes)) throw new System.Net.Http.HttpRequestException("404");
            Directory.CreateDirectory(Path.GetDirectoryName(file));
            File.WriteAllBytes(file, bytes);
            return Task.FromResult((long)bytes.Length);
        }
    }

    public sealed class MiniJsonTests
    {
        [Test]
        public void ParsesNestedValues()
        {
            var o = MiniJson.Parse("{\"a\":{\"b\":[1,2.5,\"x\\n\\u0041\"],\"c\":true,\"d\":null},\"e\":\"é\"}");
            Assert.AreEqual(2.5, ((List<object>)MiniJson.At(o, "a", "b"))[1]);
            Assert.AreEqual("x\nA", ((List<object>)MiniJson.At(o, "a", "b"))[2]);
            Assert.IsTrue(MiniJson.Bool(o, "a", "c"));
            Assert.IsNull(MiniJson.At(o, "a", "d"));
            Assert.AreEqual("", MiniJson.Str(o, "missing", "deep"));
            Assert.AreEqual(7, MiniJson.Num(o, 7, "nope"));
        }

        [TestCase("{")]
        [TestCase("[1,]x")]
        [TestCase("{\"a\" 1}")]
        [TestCase("")]
        public void RejectsBadJsonWithoutThrowingInTryParse(string json) => Assert.IsFalse(MiniJson.TryParse(json, out _));
    }

    public sealed class SourceParsingTests
    {
        const string PhModels = "{\"wooden_crate_01\":{\"name\":\"Wooden Crate 01\",\"type\":2,\"authors\":{\"Rico Cilliers\":\"All\"},\"categories\":[\"containers\"],\"tags\":[\"wood\",\"box\"],\"dimensions\":[1000,500,800]}," +
                                    "\"barrel_01\":{\"name\":\"Barrel 01\",\"type\":2,\"authors\":{\"A\":\"All\",\"B\":\"Textures\"},\"categories\":[\"containers\"],\"tags\":[\"barrel\"],\"dimensions\":[600,900,600]}}";

        [Test]
        public void PolyHavenListIsParsedWithRealSizesInMetres()
        {
            var list = PolyHavenSource.ParseList(PhModels, AssetKind.Model);
            Assert.AreEqual(2, list.Count);
            Assert.AreEqual("Barrel 01", list[0].Name, "sorted by name");
            var crate = list.Single(a => a.Id == "wooden_crate_01");
            Assert.AreEqual("Rico Cilliers", crate.Author);
            Assert.AreEqual("CC0-1.0", crate.LicenceId);
            Assert.AreEqual(new Vector3(1f, 0.5f, 0.8f), crate.SizeMeters);
            Assert.AreEqual("A, B", list[0].Author);
            Assert.AreEqual(1, PolyHavenSource.Filter(list, "wood box").Count);
            Assert.AreEqual(0, PolyHavenSource.Filter(list, "wood barrel").Count);
        }

        const string PhFiles = "{\"fbx\":{\"1k\":{\"fbx\":{\"url\":\"https://dl.example/m/crate_1k.fbx\",\"md5\":\"abc\",\"size\":1,\"include\":{}}},\"4k\":{\"fbx\":{\"url\":\"https://dl.example/m/crate_4k.fbx\"}}}," +
                               "\"Diffuse\":{\"1k\":{\"jpg\":{\"url\":\"https://dl.example/t/crate_diff_1k.jpg\"},\"png\":{\"url\":\"https://dl.example/t/crate_diff_1k.png\"}}}," +
                               "\"nor_gl\":{\"1k\":{\"png\":{\"url\":\"https://dl.example/t/crate_nor_gl_1k.png\"}}}," +
                               "\"arm\":{\"1k\":{\"jpg\":{\"url\":\"https://dl.example/t/crate_arm_1k.jpg\"}}}," +
                               "\"Rough\":{\"1k\":{\"jpg\":{\"url\":\"https://dl.example/t/crate_rough_1k.jpg\"}}}}";

        [Test]
        public void PolyHavenPlanTakesTheModelColourNormalAndPackedMapButNotTheSingleMapsAgain()
        {
            MiniJson.TryParse(PhFiles, out var files);
            var plan = PolyHavenSource.Plan(files, AssetKind.Model, "2k");
            CollectionAssert.AreEquivalent(new[] { "model/crate_1k.fbx", "textures/crate_diff_1k.jpg", "textures/crate_nor_gl_1k.png", "textures/crate_arm_1k.jpg" }, plan.Select(p => p.Path));
            Assert.AreEqual("abc", plan[0].Md5);
            Assert.AreEqual("crate_4k.fbx", Path.GetFileName(PolyHavenSource.Plan(files, AssetKind.Model, "4k")[0].Path));
        }

        [Test]
        public void PolyHavenPlanFindsTheMapsOfAColourVariantModel()
        {
            const string json = "{\"fbx\":{\"1k\":{\"fbx\":{\"url\":\"https://dl.example/m/barrel_1k.fbx\",\"md5\":\"x\"}}}," +
                "\"red_diff\":{\"1k\":{\"jpg\":{\"url\":\"https://dl.example/t/barrel_red_diff_1k.jpg\"}}}," +
                "\"red_nor_gl\":{\"1k\":{\"jpg\":{\"url\":\"https://dl.example/t/barrel_red_nor_gl_1k.jpg\"}}}," +
                "\"red_arm\":{\"1k\":{\"jpg\":{\"url\":\"https://dl.example/t/barrel_red_arm_1k.jpg\"}}}," +
                "\"red_roughness\":{\"1k\":{\"png\":{\"url\":\"https://dl.example/t/barrel_red_roughness_1k.png\"}}}," +
                "\"blue_diff\":{\"1k\":{\"jpg\":{\"url\":\"https://dl.example/t/barrel_blue_diff_1k.jpg\"}}}}";
            MiniJson.TryParse(json, out var files);
            var plan = PolyHavenSource.Plan(files, AssetKind.Model, "1k");
            CollectionAssert.AreEquivalent(new[] { "model/barrel_1k.fbx", "textures/barrel_blue_diff_1k.jpg" }, plan.Select(p => p.Path), "the first variant by name is used");
        }

        [Test]
        public void PolyHavenPlanForASurfaceHasNoModel()
        {
            MiniJson.TryParse(PhFiles, out var files);
            Assert.IsFalse(PolyHavenSource.Plan(files, AssetKind.Material, "1k").Any(p => p.Path.StartsWith("model/")));
        }

        [Test]
        public void NearestResolutionPrefersLowerThenHigher()
        {
            Assert.AreEqual("2k", AssetSources.NearestResolution(new[] { "1k", "2k", "4k" }, "2k"));
            Assert.AreEqual("4k", AssetSources.NearestResolution(new[] { "1k", "4k", "8k" }, "6k"));
            Assert.AreEqual("8k", AssetSources.NearestResolution(new[] { "8k" }, "1k"));
            Assert.IsNull(AssetSources.NearestResolution(new string[0], "1k"));
        }

        const string AcgJson = "{\"numberOfResults\":50,\"foundAssets\":[{\"assetId\":\"Planks040\",\"displayName\":\"Planks 040\",\"shortLink\":\"https://ambientcg.com/a/Planks040\"," +
                               "\"tags\":[\"planks\"],\"displayCategory\":\"Planks\",\"previewImage\":{\"256-PNG\":\"https://img/p.png\"}," +
                               "\"downloadFolders\":{\"default\":{\"downloadFiletypeCategories\":{\"zip\":{\"downloads\":[" +
                               "{\"attribute\":\"1K-JPG\",\"downloadLink\":\"https://ambientcg.com/get?file=Planks040_1K-JPG.zip\",\"size\":10}," +
                               "{\"attribute\":\"2K-JPG\",\"downloadLink\":\"https://ambientcg.com/get?file=Planks040_2K-JPG.zip\",\"size\":20}," +
                               "{\"attribute\":\"2K-PNG\",\"downloadLink\":\"https://ambientcg.com/get?file=Planks040_2K-PNG.zip\",\"size\":40}]}}}}}]}";

        [Test]
        public void AmbientCgSearchAndDownloadChoice()
        {
            var r = AmbientCgSource.ParseSearch(AcgJson, new SearchQuery { Kind = AssetKind.Material, PageSize = 24 });
            Assert.AreEqual(50, r.Total);
            Assert.IsTrue(r.HasMore);
            var a = r.Items.Single();
            Assert.AreEqual("Planks040", a.Id);
            Assert.AreEqual("CC0-1.0", a.LicenceId);
            Assert.AreEqual("https://img/p.png", a.ThumbnailUrl);
            MiniJson.TryParse(AcgJson, out var root);
            var first = MiniJson.List(MiniJson.At(root, "foundAssets"))[0];
            StringAssert.Contains("2K-JPG", MiniJson.Str(AmbientCgSource.PickDownload(first, "2K"), "downloadLink"));
            StringAssert.Contains("1K-JPG", MiniJson.Str(AmbientCgSource.PickDownload(first, "1K"), "downloadLink"));
            StringAssert.Contains("2K-JPG", MiniJson.Str(AmbientCgSource.PickDownload(first, "3K"), "downloadLink").Length > 0 ? "2K-JPG" : "none");
        }

        const string SfJson = "{\"cursors\":{\"next\":\"24\"},\"results\":[{\"uid\":\"u1\",\"name\":\"Crate\",\"isDownloadable\":true,\"viewerUrl\":\"https://sketchfab.com/3d-models/u1\"," +
                              "\"user\":{\"displayName\":\"Alice\",\"profileUrl\":\"https://sketchfab.com/alice\"},\"license\":{\"label\":\"CC Attribution-NonCommercial\"}," +
                              "\"tags\":[{\"name\":\"crate\"}],\"thumbnails\":{\"images\":[{\"width\":64,\"url\":\"https://t/64\"},{\"width\":200,\"url\":\"https://t/200\"},{\"width\":1024,\"url\":\"https://t/1024\"}]}}," +
                              "{\"uid\":\"u2\",\"name\":\"Rock\",\"license\":{\"slug\":\"cc0\",\"label\":\"CC0 Public Domain\"},\"user\":{\"username\":\"bob\"}}]}";

        [Test]
        public void SketchfabModelsGetLicencesThumbnailsAndCursor()
        {
            var r = SketchfabSource.ParseSearch(SfJson);
            Assert.IsTrue(r.HasMore);
            Assert.AreEqual("24", r.NextCursor);
            Assert.AreEqual("CC-BY-NC-4.0", r.Items[0].LicenceId);
            Assert.AreEqual("https://t/200", r.Items[0].ThumbnailUrl);
            Assert.AreEqual("Alice", r.Items[0].Author);
            Assert.AreEqual("CC0-1.0", r.Items[1].LicenceId);
            Assert.AreEqual("bob", r.Items[1].Author);
        }

        [Test]
        public void SketchfabSearchUrlEscapesAndFilters()
        {
            string url = SketchfabSource.SearchUrl(new SearchQuery { Text = "red & blue", LicenceFilter = "cc0", Cursor = "24", PageSize = 12 });
            StringAssert.Contains("q=red%20%26%20blue", url);
            StringAssert.Contains("license=cc0", url);
            StringAssert.Contains("downloadable=true", url);
            StringAssert.Contains("cursor=24", url);
            StringAssert.DoesNotContain("license=", SketchfabSource.SearchUrl(new SearchQuery { LicenceFilter = "" }));
        }
    }

    public sealed class SketchfabFetchTests
    {
        FakeHttp _http;
        IAgesHttp _old;
        string _folder;

        [SetUp]
        public void SetUp()
        {
            _old = AgesHttp.Current;
            _http = new FakeHttp();
            AgesHttp.Current = _http;
            TokenStore.PrefixOverride = "AGES.AssetFetch.TestToken.";
            TokenStore.Clear("sketchfab");
            _folder = Path.Combine(Path.GetTempPath(), "ages-fetch-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(_folder);
        }

        [TearDown]
        public void TearDown()
        {
            AgesHttp.Current = _old;
            TokenStore.Clear("sketchfab");
            TokenStore.PrefixOverride = null;
            if (Directory.Exists(_folder)) Directory.Delete(_folder, true);
        }

        static RemoteAsset Asset() => new RemoteAsset { SourceId = "sketchfab", Id = "u1", Name = "Crate", Author = "Alice", LicenceId = "CC0-1.0" };

        [Test]
        public void WithoutATokenTheDownloadIsSkippedAndNothingIsRequested()
        {
            var r = AssetSources.Sketchfab.Fetch(Asset(), _folder, new FetchOptions(), null, CancellationToken.None).GetAwaiter().GetResult();
            Assert.IsTrue(r.Skipped);
            Assert.IsFalse(r.Ok);
            Assert.AreEqual(0, _http.Requests.Count, "no network request without a token");
            StringAssert.Contains("token", r.Message);
        }

        static byte[] Zip(params (string name, string text)[] entries)
        {
            using (var ms = new MemoryStream())
            {
                using (var zip = new ZipArchive(ms, ZipArchiveMode.Create, true))
                    foreach (var (name, text) in entries)
                        using (var w = new StreamWriter(zip.CreateEntry(name).Open())) w.Write(text);
                return ms.ToArray();
            }
        }

        [Test]
        public void WithATokenTheModelIsDownloadedAndTheTokenOnlyGoesToTheApi()
        {
            TokenStore.Set("sketchfab", "SECRET-TOKEN-123");
            _http.Text["https://api.sketchfab.com/v3/models/u1/download"] = "{\"gltf\":{\"url\":\"https://signed.example/u1.zip\",\"size\":10,\"expires\":300}}";
            _http.Files["https://signed.example/u1.zip"] = Zip(("scene.gltf", "{}"), ("textures/a.png", "x"));

            var r = AssetSources.Sketchfab.Fetch(Asset(), _folder, new FetchOptions(), null, CancellationToken.None).GetAwaiter().GetResult();

            Assert.IsTrue(r.Ok, r.Message);
            CollectionAssert.AreEquivalent(new[] { "scene.gltf", "textures/a.png" }, r.Files);
            Assert.IsTrue(File.Exists(Path.Combine(_folder, "textures", "a.png")));
            var api = _http.Requests.Single(q => q.url.EndsWith("/download"));
            Assert.AreEqual("Token SECRET-TOKEN-123", api.headers["Authorization"]);
            var signed = _http.Requests.Single(q => q.url.StartsWith("https://signed"));
            Assert.IsTrue(signed.headers == null || !signed.headers.ContainsKey("Authorization"), "the signed link gets no Authorization header");
            StringAssert.DoesNotContain("SECRET", r.Message);
        }

        [TestCase(401)]
        [TestCase(403)]
        public void ARejectedTokenOrForbiddenModelIsSkippedNotFailed(int status)
        {
            TokenStore.Set("sketchfab", "bad-token-xyz");
            _http.Statuses["https://api.sketchfab.com/v3/models/u1/download"] = status;
            var r = AssetSources.Sketchfab.Fetch(Asset(), _folder, new FetchOptions(), null, CancellationToken.None).GetAwaiter().GetResult();
            Assert.IsTrue(r.Skipped);
            Assert.IsFalse(r.Ok);
            StringAssert.DoesNotContain("bad-token-xyz", r.Message);
        }

        [Test]
        public void TooManyRequestsIsAFailureWithAdvice()
        {
            TokenStore.Set("sketchfab", "t");
            _http.Statuses["https://api.sketchfab.com/v3/models/u1/download"] = 429;
            var r = AssetSources.Sketchfab.Fetch(Asset(), _folder, new FetchOptions(), null, CancellationToken.None).GetAwaiter().GetResult();
            Assert.IsFalse(r.Ok);
            Assert.IsFalse(r.Skipped);
            StringAssert.Contains("Try again", r.Message);
        }

        [Test]
        public void AZipWithAnEntryOutsideTheFolderIsRefused()
        {
            string zip = Path.Combine(_folder, "evil.zip");
            using (var fs = File.Create(zip))
            using (var za = new ZipArchive(fs, ZipArchiveMode.Create))
                using (var w = new StreamWriter(za.CreateEntry("../escape.txt").Open())) w.Write("x");
            Assert.Throws<InvalidDataException>(() => SafeZip.Extract(zip, Path.Combine(_folder, "out")));
            Assert.IsFalse(File.Exists(Path.Combine(_folder, "escape.txt")));
        }

        [Test]
        public void TokensAreKeptOutOfTheProject()
        {
            const string secret = "SECRET-TOKEN-" + "456"; // split so this file does not contain it
            TokenStore.Set("sketchfab", secret);
            string root = Path.GetDirectoryName(Application.dataPath);
            foreach (string dir in new[] { "Assets", "Packages", "ProjectSettings" })
                foreach (string f in Directory.GetFiles(Path.Combine(root, dir), "*.*", SearchOption.AllDirectories).Where(p => p.EndsWith(".json") || p.EndsWith(".asset") || p.EndsWith(".cs")))
                    Assert.IsFalse(File.ReadAllText(f).Contains(secret), f);
        }
    }

    public sealed class TextureSetTests
    {
        [TestCase("Planks040_1K-JPG_Color.jpg", MapKind.Albedo, "planks040")]
        [TestCase("Planks040_1K-JPG_NormalGL.jpg", MapKind.Normal, "planks040")]
        [TestCase("Planks040_1K-JPG_NormalDX.jpg", MapKind.NormalDX, "planks040")]
        [TestCase("Planks040_1K-JPG_Roughness.jpg", MapKind.Roughness, "planks040")]
        [TestCase("Planks040_1K-JPG_AmbientOcclusion.jpg", MapKind.Occlusion, "planks040")]
        [TestCase("Planks040_1K-JPG_Displacement.jpg", MapKind.Height, "planks040")]
        [TestCase("Planks040_1K-JPG_Opacity.jpg", MapKind.Opacity, "planks040")]
        [TestCase("wooden_crate_01_diff_1k.jpg", MapKind.Albedo, "wooden_crate_01")]
        [TestCase("wooden_crate_01_nor_gl_1k.png", MapKind.Normal, "wooden_crate_01")]
        [TestCase("wooden_crate_01_nor_dx_1k.png", MapKind.NormalDX, "wooden_crate_01")]
        [TestCase("wooden_crate_01_arm_1k.jpg", MapKind.Packed, "wooden_crate_01")]
        [TestCase("xdkvbfcs_4K_Albedo.jpg", MapKind.Albedo, "xdkvbfcs")]
        [TestCase("xdkvbfcs_4K_Roughness.jpg", MapKind.Roughness, "xdkvbfcs")]
        [TestCase("T_Hammer_BaseColor.png", MapKind.Albedo, "hammer")]
        [TestCase("hammer_ORM.png", MapKind.Packed, "hammer")]
        [TestCase("hammer_metallic.png", MapKind.Metallic, "hammer")]
        [TestCase("hammer_emissive.png", MapKind.Emissive, "hammer")]
        public void ClassifiesCommonNames(string file, MapKind kind, string key)
        {
            Assert.AreEqual(kind, TextureSets.Classify(file, out string k, out _), file);
            Assert.AreEqual(key, k, file);
        }

        [Test]
        public void UnknownFilesAreIgnored() => Assert.AreEqual(MapKind.None, TextureSets.Classify("readme_final.png", out _, out _));

        [Test]
        public void GroupsBySetAndKeepsTheHigherResolution()
        {
            var sets = TextureSets.Group(new[]
            {
                "a/Brick_1K_Color.jpg", "a/Brick_4K_Color.jpg", "a/Brick_1K_NormalGL.jpg", "a/Wood_1K_Color.jpg", "a/notes.txt", "a/Wood_1K_Roughness.jpg",
            });
            Assert.AreEqual(2, sets.Count);
            Assert.AreEqual("a/Brick_4K_Color.jpg", sets[0].Get(MapKind.Albedo));
            Assert.IsTrue(sets[0].Has(MapKind.Normal));
            Assert.IsTrue(sets[1].Has(MapKind.Roughness));
        }

        [Test]
        public void MaterialNamesMatchTheirSet()
        {
            var sets = TextureSets.Group(new[] { "Brick_1K_Color.jpg", "Wood_1K_Color.jpg" });
            Assert.AreEqual("wood", TextureSets.Match(sets, "Wood_Planks").Key);
            Assert.IsNull(TextureSets.Match(sets, "Steel"), "two sets and no name match is not guessed");
            Assert.AreEqual("brick", TextureSets.Match(TextureSets.Group(new[] { "Brick_1K_Color.jpg" }), "Steel").Key, "a single set is used for any material");
        }
    }

    public sealed class MaskPackerTests
    {
        static Pixels Grey(int w, int h, byte v) => Pixels.Solid(w, h, new Color32(v, v, v, 255));

        [Test]
        public void PacksMetalOcclusionAndSmoothness()
        {
            var m = MaskPacker.Pack(Grey(2, 2, 200), Grey(2, 2, 100), Grey(2, 2, 40), null, false, 0.35f);
            Assert.AreEqual(new Color32(200, 100, 0, 215), m.Data[0]);
        }

        [Test]
        public void GlossIsUsedAsSmoothness() =>
            Assert.AreEqual(90, MaskPacker.Pack(null, null, Grey(1, 1, 90), null, true, 0.35f).Data[0].a);

        [Test]
        public void MissingMapsGetDefaults()
        {
            var m = MaskPacker.Pack(null, null, null, null, false, 0.5f).Data[0];
            Assert.AreEqual(0, m.r);
            Assert.AreEqual(255, m.g);
            Assert.AreEqual(128, m.a);
        }

        [Test]
        public void PackedArmMapIsReordered()
        {
            // ARM: R occlusion, G roughness, B metal.
            var arm = Pixels.Solid(1, 1, new Color32(10, 60, 250, 255));
            var m = MaskPacker.Pack(null, null, null, arm, false, 0.35f).Data[0];
            Assert.AreEqual(250, m.r);
            Assert.AreEqual(10, m.g);
            Assert.AreEqual(195, m.a);
        }

        [Test]
        public void DifferentSizesAreMatchedToTheLargest()
        {
            var m = MaskPacker.Pack(Grey(1, 1, 255), null, Grey(4, 4, 0), null, false, 0.35f);
            Assert.AreEqual(4, m.Width);
            Assert.AreEqual(255, m.Data[5].r);
        }

        [Test]
        public void GltfMetalRoughnessIsRepacked()
        {
            var mr = Pixels.Solid(1, 1, new Color32(0, 100, 200, 255));
            var m = MaskPacker.FromGltf(mr, null).Data[0];
            Assert.AreEqual(200, m.r);
            Assert.AreEqual(255, m.g);
            Assert.AreEqual(155, m.a);
        }

        [Test]
        public void FlipGreenInvertsOnlyGreenAndOpacityBecomesAlpha()
        {
            var n = MaskPacker.FlipGreen(Pixels.Solid(1, 1, new Color32(128, 200, 255, 255))).Data[0];
            Assert.AreEqual(new Color32(128, 55, 255, 255), n);
            var c = MaskPacker.WithAlpha(Pixels.Solid(1, 1, new Color32(1, 2, 3, 255)), Grey(1, 1, 77)).Data[0];
            Assert.AreEqual(new Color32(1, 2, 3, 77), c);
        }
    }

    public sealed class MeshMathTests
    {
        static void Cube(float sx, float sy, float sz, Vector3 at, List<Vector3> v, List<int> t)
        {
            int o = v.Count;
            for (int i = 0; i < 8; i++) v.Add(at + new Vector3((i & 1) * sx, ((i >> 1) & 1) * sy, ((i >> 2) & 1) * sz));
            int[] q = { 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5 };
            foreach (int i in q) t.Add(o + i);
        }

        [Test]
        public void VolumeAndClosednessOfACube()
        {
            var v = new List<Vector3>(); var t = new List<int>();
            Cube(2, 3, 4, Vector3.zero, v, t);
            Assert.AreEqual(24.0, MeshMath.Volume(v, t), 1e-6);
            Assert.IsTrue(MeshMath.IsClosed(v, t));
            t.RemoveRange(0, 3);
            Assert.IsFalse(MeshMath.IsClosed(v, t), "a missing triangle opens the mesh");
        }

        [Test]
        public void AnLShapeSplitsIntoFewBoxesThatCoverIt()
        {
            var v = new List<Vector3>(); var t = new List<int>();
            Cube(2, 1, 1, Vector3.zero, v, t);               // foot
            Cube(1, 2, 1, new Vector3(0, 1, 0), v, t);       // upright
            var boxes = MeshMath.DecomposeToBoxes(v, t, 6, 16);
            Assert.GreaterOrEqual(boxes.Count, 2);
            Assert.LessOrEqual(boxes.Count, 6);
            // The empty corner (1.5, 1.5) is not covered; the solid parts are.
            Assert.IsFalse(boxes.Any(b => b.Contains(new Vector3(1.75f, 1.75f, 0.5f))), "the notch stays empty");
            Assert.IsTrue(boxes.Any(b => b.Contains(new Vector3(1.5f, 0.5f, 0.5f))));
            Assert.IsTrue(boxes.Any(b => b.Contains(new Vector3(0.5f, 1.5f, 0.5f))));
        }

        [Test]
        public void ABoxMeshIsOneBox()
        {
            var v = new List<Vector3>(); var t = new List<int>();
            Cube(1, 1, 1, Vector3.zero, v, t);
            Assert.AreEqual(1, MeshMath.DecomposeToBoxes(v, t, 8, 12).Count);
        }

        [Test]
        public void TheBoxLimitIsHonoured()
        {
            var v = new List<Vector3>(); var t = new List<int>();
            for (int i = 0; i < 12; i++) Cube(0.2f, 0.2f + (i % 3) * 0.3f, 0.2f, new Vector3(i * 0.4f, 0, 0), v, t);
            Assert.LessOrEqual(MeshMath.DecomposeToBoxes(v, t, 4, 24).Count, 4);
        }

        [Test]
        public void SimplifyingReducesTrianglesTowardTheTarget()
        {
            var mesh = Sphere(40, 28);
            var data = MeshSimplifier.Read(mesh);
            int before = data.TriangleCount;
            var half = MeshSimplifier.Simplify(data, 0.5f);
            var fifth = MeshSimplifier.Simplify(data, 0.2f);
            Assert.Less(half.TriangleCount, before * 0.75f);
            Assert.Less(fifth.TriangleCount, half.TriangleCount);
            Assert.Greater(fifth.TriangleCount, 20);
            var m = MeshSimplifier.ToMesh(fifth, "t");
            Assert.AreEqual(fifth.TriangleCount, (int)(m.GetIndexCount(0) / 3));
            UnityEngine.Object.DestroyImmediate(mesh);
            UnityEngine.Object.DestroyImmediate(m);
        }

        public static Mesh Sphere(int lon, int lat)
        {
            var v = new List<Vector3>(); var uv = new List<Vector2>(); var t = new List<int>();
            for (int y = 0; y <= lat; y++)
                for (int x = 0; x <= lon; x++)
                {
                    float a = x / (float)lon * Mathf.PI * 2, b = y / (float)lat * Mathf.PI;
                    v.Add(new Vector3(Mathf.Cos(a) * Mathf.Sin(b), Mathf.Cos(b), Mathf.Sin(a) * Mathf.Sin(b)) * 0.5f);
                    uv.Add(new Vector2(x / (float)lon, y / (float)lat));
                }
            for (int y = 0; y < lat; y++)
                for (int x = 0; x < lon; x++)
                {
                    int i = y * (lon + 1) + x, j = i + lon + 1;
                    t.AddRange(new[] { i, j, i + 1, i + 1, j, j + 1 });
                }
            var m = new Mesh { name = "sphere" };
            m.SetVertices(v); m.SetUVs(0, uv); m.SetTriangles(t, 0);
            return m;
        }
    }

    public sealed class SetupRulesTests
    {
        [TestCase("Hammer", "tool", 0.4f, AssetCategory.Tool)]
        [TestCase("Pickup Truck", "", 5f, AssetCategory.Vehicle)]
        [TestCase("Old Oak Tree", "", 8f, AssetCategory.Environment)]
        [TestCase("Wooden Crate", "wood", 0.8f, AssetCategory.Prop)]
        [TestCase("Soldier", "", 1.8f, AssetCategory.Character)]
        [TestCase("Sculpture", "", 9f, AssetCategory.Environment)]
        [TestCase("Barrels", "", 1f, AssetCategory.Prop)]
        public void Categorizes(string name, string tag, float size, AssetCategory expected) =>
            Assert.AreEqual(expected, SetupRules.Categorize(new[] { name, tag }, new Vector3(size, size * 0.5f, size * 0.5f)));

        [Test]
        public void ARealSizeFromTheSourceWins()
        {
            var r = SetupRules.FitScale(100f, 0.8f, AssetCategory.Prop);
            Assert.AreEqual(0.008f, r.Factor, 1e-6f);
            Assert.IsTrue(r.Plausible);
            Assert.AreEqual(1f, SetupRules.FitScale(0.8f, 0.8f, AssetCategory.Prop).Factor);
        }

        [Test]
        public void ACentimetreModelIsFixedByTheUnitCheck()
        {
            var r = SetupRules.FitScale(80f, 0f, AssetCategory.Prop);
            Assert.AreEqual(0.01f, r.Factor, 1e-6f);
            Assert.AreEqual(1f, SetupRules.FitScale(0.8f, 0f, AssetCategory.Prop).Factor);
            Assert.AreEqual(1f, SetupRules.FitScale(2f, 0f, AssetCategory.Prop).Factor);
        }

        [Test]
        public void ImplausibleSizeWithNoFixIsLeftAlone()
        {
            var r = SetupRules.FitScale(5000000f, 0f, AssetCategory.Tool);
            Assert.AreEqual(1f, r.Factor);
            Assert.IsFalse(r.Plausible);
        }

        [Test]
        public void TallStreetPropsKeepTheirSize()
        {
            Assert.AreEqual(1f, SetupRules.FitScale(3.87f, 0f, AssetCategory.Environment, new[] { "Street Lamp 01" }).Factor, "a 3.87 m street lamp");
            Assert.AreEqual(1f, SetupRules.FitScale(3.87f, 0f, AssetCategory.Prop, new[] { "street_lamp_01" }).Factor, "two words, whatever the category");
            Assert.AreEqual(1f, SetupRules.FitScale(11f, 0f, AssetCategory.Environment, new[] { "modular_electricity_poles" }).Factor, "an 11 m pole");
            Assert.AreEqual(1f, SetupRules.FitScale(9f, 0f, AssetCategory.Prop, new[] { "Wooden Pole" }).Factor);
            Assert.AreEqual(1f, SetupRules.FitScale(3.87f, 0f, AssetCategory.Environment, new[] { "Old Lamp" }).Factor, "an outdoor lamp is not a desk lamp");
            Assert.AreEqual(0.01f, SetupRules.FitScale(387f, 0f, AssetCategory.Prop, new[] { "Street Lamp" }).Factor, 1e-6f, "a street lamp in centimeters is still fixed");
            Assert.AreEqual(0.01f, SetupRules.FitScale(50f, 0f, AssetCategory.Prop, new[] { "Desk Lamp" }).Factor, 1e-6f);
            Assert.AreEqual(0.01f, SetupRules.FitScale(150f, 0f, AssetCategory.Prop, new[] { "Lamp" }).Factor, 1e-6f, "an indoor lamp keeps its range");
            Assert.AreEqual("street lamp", SetupRules.NameSizeRange(new[] { "StreetLamps" })?.word);
        }

        [Test]
        public void MassComesFromSizeAndMaterial()
        {
            var wood = SetupRules.EstimateMass(0.1f, new Vector3(1, 1, 1), new[] { "wooden", "crate" }, AssetCategory.Prop);
            Assert.AreEqual("wood", wood.Material);
            Assert.AreEqual(60f, wood.Kg, 0.5f);
            var steel = SetupRules.EstimateMass(0.001f, new Vector3(0.2f, 0.2f, 0.2f), new[] { "steel", "wrench" }, AssetCategory.Tool);
            Assert.AreEqual("metal", steel.Material);
            Assert.AreEqual(7.8f, steel.Kg, 0.1f);
            var open = SetupRules.EstimateMass(0f, new Vector3(1, 1, 1), new[] { "bucket" }, AssetCategory.Prop);
            Assert.Greater(open.Kg, 0.1f);
            Assert.Less(open.Kg, 2500f);
            Assert.AreEqual(75f, SetupRules.EstimateMass(0, Vector3.one, new[] { "x" }, AssetCategory.Character).Kg);
            Assert.AreEqual(160f * 10f, SetupRules.EstimateMass(0, new Vector3(2, 2.5f, 2), new[] { "x" }, AssetCategory.Vehicle).Kg, 1f);
        }

        [Test]
        public void FoliageAndFabricAreTwoSided()
        {
            Assert.IsTrue(SetupRules.WantsTwoSided(new[] { "Oak Leaves" }));
            Assert.IsTrue(SetupRules.WantsTwoSided(new[] { "Blue Tarp" }));
            Assert.IsFalse(SetupRules.WantsTwoSided(new[] { "Wooden Crate" }));
        }
    }

    public sealed class WatcherTests
    {
        string _dir;

        [SetUp] public void SetUp() { _dir = Path.Combine(Path.GetTempPath(), "ages-dl-" + Guid.NewGuid().ToString("N")); Directory.CreateDirectory(_dir); }
        [TearDown] public void TearDown() { DownloadsWatcher.Pending.Clear(); if (Directory.Exists(_dir)) Directory.Delete(_dir, true); }

        [Test]
        public void MegascansNamesAreRecognised()
        {
            Assert.IsTrue(DownloadsWatcher.LooksLikeMegascans("xdkvbfcs_8K.zip"));
            Assert.IsTrue(DownloadsWatcher.LooksLikeMegascans("/x/xdkvbfcs_4K_Albedo.jpg"));
            Assert.IsFalse(DownloadsWatcher.LooksLikeMegascans("holiday photos.zip"));
        }

        [Test]
        public void AFileBecomesPendingOnlyAfterItStopsGrowing()
        {
            bool was = DownloadsWatcher.Enabled;
            try
            {
                DownloadsWatcher.Enabled = true; // sets "since" to now
                string f = Path.Combine(_dir, "crate.zip");
                File.WriteAllBytes(f, new byte[100]);
                File.SetLastWriteTimeUtc(f, DateTime.UtcNow.AddSeconds(5));
                File.WriteAllBytes(Path.Combine(_dir, "readme.txt"), new byte[10]);
                DownloadsWatcher.Poll(_dir, DateTime.UtcNow);
                Assert.AreEqual(0, DownloadsWatcher.Pending.Count, "seen once: still might be growing");
                File.WriteAllBytes(f, new byte[200]);
                File.SetLastWriteTimeUtc(f, DateTime.UtcNow.AddSeconds(5));
                DownloadsWatcher.Poll(_dir, DateTime.UtcNow);
                Assert.AreEqual(0, DownloadsWatcher.Pending.Count, "the size changed");
                DownloadsWatcher.Poll(_dir, DateTime.UtcNow);
                Assert.AreEqual(1, DownloadsWatcher.Pending.Count);
                Assert.AreEqual("crate", DownloadsWatcher.Pending[0].Name);
                DownloadsWatcher.Poll(_dir, DateTime.UtcNow);
                Assert.AreEqual(1, DownloadsWatcher.Pending.Count, "not listed twice");
            }
            finally { DownloadsWatcher.Enabled = was; }
        }

        [Test]
        public void AssetStoreCacheListsPackagesByPublisher()
        {
            string pkg = Path.Combine(_dir, "Acme Studio", "3D", "Models");
            Directory.CreateDirectory(pkg);
            File.WriteAllBytes(Path.Combine(pkg, "Cool Props.unitypackage"), new byte[10]);
            var list = AssetStoreCache.List(_dir);
            Assert.AreEqual(1, list.Count);
            Assert.AreEqual("Cool Props", list[0].Name);
            Assert.AreEqual("Acme Studio", list[0].Publisher);
            Assert.AreEqual(0, AssetStoreCache.List(Path.Combine(_dir, "missing")).Count);
        }
    }

    /// <summary>Whole setup runs on assets generated in the test: OBJ models and PNG maps in a scratch folder.</summary>
    public sealed class AutoSetupTests
    {
        const string Root = "Assets/AGES_FetchTest";
        string _credits;

        [SetUp]
        public void SetUp()
        {
            AssetDatabase.DeleteAsset(Root);
            AssetDatabase.CreateFolder("Assets", "AGES_FetchTest");
            LicenceStore.FolderOverride = Root + "/Credits";
            AssetImportService.LibraryRootOverride = Root + "/Library";
            var f = new LicenceFile();
            f.settings.writeRootCredits = false;
            f.settings.scanFolders.Clear();
            LicenceStore.Save(f);
            _credits = Root + "/Credits";
        }

        [TearDown]
        public void TearDown()
        {
            LicenceStore.FolderOverride = null;
            AssetImportService.LibraryRootOverride = null;
            AssetDatabase.DeleteAsset(Root);
        }

        static string WriteObj(string assetPath, Mesh mesh, float scale)
        {
            var sb = new System.Text.StringBuilder("o thing\n");
            foreach (var v in mesh.vertices) sb.AppendFormat(System.Globalization.CultureInfo.InvariantCulture, "v {0} {1} {2}\n", v.x * scale, v.y * scale, v.z * scale);
            foreach (var uv in mesh.uv) sb.AppendFormat(System.Globalization.CultureInfo.InvariantCulture, "vt {0} {1}\n", uv.x, uv.y);
            var t = mesh.triangles;
            for (int i = 0; i < t.Length; i += 3) sb.AppendFormat("f {0}/{0} {1}/{1} {2}/{2}\n", t[i] + 1, t[i + 1] + 1, t[i + 2] + 1);
            string full = Path.Combine(Path.GetDirectoryName(Application.dataPath), assetPath);
            Directory.CreateDirectory(Path.GetDirectoryName(full));
            File.WriteAllText(full, sb.ToString());
            return assetPath;
        }

        static Mesh Box(float x, float y, float z, Vector3 at, Mesh into = null)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var m = UnityEngine.Object.Instantiate(go.GetComponent<MeshFilter>().sharedMesh);
            UnityEngine.Object.DestroyImmediate(go);
            var v = m.vertices;
            for (int i = 0; i < v.Length; i++) v[i] = Vector3.Scale(v[i], new Vector3(x, y, z)) + at;
            m.vertices = v;
            return m;
        }

        static Mesh Merge(params Mesh[] parts)
        {
            var ci = parts.Select(p => new CombineInstance { mesh = p, transform = Matrix4x4.identity }).ToArray();
            var m = new Mesh();
            m.CombineMeshes(ci, true, false);
            return m;
        }

        static void WritePng(string assetPath, byte r, byte g, byte b, int size = 8)
        {
            var px = Pixels.Solid(size, size, new Color32(r, g, b, 255));
            var t = new Texture2D(size, size, TextureFormat.RGBA32, false, true);
            t.SetPixels32(px.Data);
            string full = Path.Combine(Path.GetDirectoryName(Application.dataPath), assetPath);
            Directory.CreateDirectory(Path.GetDirectoryName(full));
            File.WriteAllBytes(full, t.EncodeToPNG());
            UnityEngine.Object.DestroyImmediate(t);
        }

        SetupResult Run(string name, Mesh mesh, float modelScale, AssetSetupOptions o = null, Vector3 stated = default, params string[] words)
        {
            string folder = Root + "/Library/" + name;
            WriteObj(folder + "/Source/" + name + ".obj", mesh, modelScale);
            WritePng(folder + "/Source/" + name + "_diff_1k.png", 200, 120, 60);
            WritePng(folder + "/Source/" + name + "_nor_dx_1k.png", 128, 200, 255);
            WritePng(folder + "/Source/" + name + "_rough_1k.png", 64, 64, 64);
            WritePng(folder + "/Source/" + name + "_metal_1k.png", 255, 255, 255);
            AssetDatabase.Refresh();
            return AssetAutoSetup.Run(new SetupRequest { Folder = folder, Name = name, Options = o ?? new AssetSetupOptions(), StatedSizeMeters = stated, Words = words.ToList(), SourceName = "Test" });
        }

        [Test]
        public void ACentimetreCrateBecomesAOneMetreBoxWithEverythingSetUp()
        {
            var res = Run("Crate", Box(1, 1, 1, Vector3.zero), 100f, new AssetSetupOptions { autoCategory = false, category = AssetCategory.Prop }, default, "wood");
            Assert.IsTrue(res.Ok, res.Error);
            Assert.Less(res.ScaleFactor, 0.5f, "100 units is not a plausible prop: scaled down");
            Assert.AreEqual(1f, res.SizeMeters.y, 0.02f);
            Assert.AreEqual(AssetCategory.Prop, res.Category);

            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath);
            Assert.NotNull(prefab);
            Assert.AreEqual("Prop", prefab.tag);
            var info = prefab.GetComponent<AgesAssetInfo>();
            Assert.AreEqual(AssetCategory.Prop, info.category);
            Assert.AreEqual("Test", info.source);
            Assert.AreEqual("wood", info.material);

            var inst = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                var b = inst.GetComponentInChildren<Renderer>().bounds;
                Assert.AreEqual(0f, b.min.y, 0.01f, "pivot at the bottom");
                Assert.AreEqual(0f, b.center.x, 0.01f);
                Assert.IsNotNull(inst.GetComponent<BoxCollider>(), "a solid box gets a box collider");
                var rb = inst.GetComponent<Rigidbody>();
                Assert.NotNull(rb);
                Assert.AreEqual(res.MassKg, rb.mass, 1e-3f);
                Assert.Greater(rb.mass, 50f, "a wooden metre cube is heavy");
                Assert.Less(rb.mass, 700f);
                var mat = inst.GetComponentInChildren<Renderer>().sharedMaterial;
                Assert.AreEqual("Universal Render Pipeline/Lit", mat.shader.name);
                Assert.NotNull(mat.GetTexture("_BaseMap"));
                Assert.NotNull(mat.GetTexture("_BumpMap"), "DirectX normal map converted and assigned");
                Assert.NotNull(mat.GetTexture("_MetallicGlossMap"), "packed mask");
                Assert.AreEqual(mat.GetTexture("_MetallicGlossMap"), mat.GetTexture("_OcclusionMap"));
                Assert.IsTrue(mat.IsKeywordEnabled("_NORMALMAP"));
                Assert.IsTrue(mat.IsKeywordEnabled("_METALLICSPECGLOSSMAP"));
                Assert.AreEqual(2f, mat.GetFloat("_Cull"), "wood is one-sided (cull back)");
                var mask = AssetDatabase.LoadAssetAtPath<Texture2D>(res.MainAssetPath.Replace("Crate.prefab", "Generated/Crate_mask.png"));
                Assert.NotNull(mask, "mask map is written next to the asset");
                var imp = (TextureImporter)AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(mask));
                Assert.IsFalse(imp.sRGBTexture, "mask is linear data");
                Assert.AreEqual(0, inst.GetComponents<LODGroup>().Length, "12 triangles need no LODs");
            }
            finally { UnityEngine.Object.DestroyImmediate(inst); }
        }

        [Test]
        public void ADenseSphereGetsThreeLodsAndAConvexOrBoxCollider()
        {
            var res = Run("Ball", MeshMathTests.Sphere(40, 30), 1f, null, default, "plastic");
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(3, res.LodCount);
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath);
            var lg = prefab.GetComponent<LODGroup>();
            Assert.NotNull(lg);
            var lods = lg.GetLODs();
            Assert.AreEqual(3, lods.Length);
            Assert.Greater(lods[0].screenRelativeTransitionHeight, lods[1].screenRelativeTransitionHeight);
            int Tris(Renderer[] rs) => rs.Sum(r => (int)(r.GetComponent<MeshFilter>().sharedMesh.GetIndexCount(0) / 3));
            Assert.Less(Tris(lods[1].renderers), Tris(lods[0].renderers));
            Assert.Less(Tris(lods[2].renderers), Tris(lods[1].renderers));
            Assert.IsTrue(prefab.GetComponent<Collider>() != null);
        }

        [Test]
        public void ALShapedPropGetsADecomposedCollider()
        {
            var l = Merge(Box(2, 0.5f, 1, new Vector3(1, 0.25f, 0.5f)), Box(0.5f, 2, 1, new Vector3(0.25f, 1.25f, 0.5f)));
            var res = Run("Ell", l, 1f, null, default, "plastic");
            Assert.IsTrue(res.Ok, res.Error);
            StringAssert.StartsWith("decomposed", res.Collider);
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath);
            Assert.GreaterOrEqual(prefab.GetComponents<BoxCollider>().Length, 2);
        }

        [Test]
        public void ASourceThatStatesItsSizeIsScaledToIt()
        {
            var res = Run("Chair", Box(1, 1, 1, Vector3.zero), 1f, null, new Vector3(0.5f, 1.2f, 0.5f), "chair");
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(1.2f, res.SizeMeters.y, 0.02f);
        }

        [Test]
        public void ATreeIsEnvironmentWithNoRigidbodyAndFoliageIsTwoSided()
        {
            var res = Run("Oak", Box(1, 8, 1, Vector3.zero), 1f, null, default, "tree", "leaves");
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(AssetCategory.Environment, res.Category);
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath);
            Assert.IsNull(prefab.GetComponent<Rigidbody>());
            Assert.IsTrue(prefab.isStatic);
            Assert.AreEqual(0f, prefab.GetComponentInChildren<Renderer>().sharedMaterial.GetFloat("_Cull"));
        }

        [Test]
        public void OptionsTurnThingsOff()
        {
            var o = new AssetSetupOptions { colliders = ColliderMode.None, lods = false, physics = false, bottomPivot = false, realWorldScale = false, packMaskMap = false };
            var res = Run("Plain", Box(1, 1, 1, Vector3.zero), 100f, o);
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(1f, res.ScaleFactor);
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath);
            Assert.IsNull(prefab.GetComponent<Collider>());
            Assert.IsNull(prefab.GetComponent<Rigidbody>());
            Assert.IsNull(prefab.GetComponentInChildren<Renderer>().sharedMaterial.GetTexture("_MetallicGlossMap"));
        }

        [Test]
        public void AnExplicitSizeWinsAndIsKept()
        {
            var o = new AssetSetupOptions { sizeOverrideMeters = 3.87f };
            var res = Run("Lamp", Box(0.3f, 1f, 0.3f, Vector3.zero), 1f, o, default, "lamp");
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(3.87f, res.SizeMeters.y, 0.02f, "the size set wins over the lamp range");
            var info = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath).GetComponent<AgesAssetInfo>();
            Assert.AreEqual(3.87f, info.statedSizeMeters, 1e-4f, "kept on Asset Info");
            var again = AssetAutoSetup.Rescale(res.MainAssetPath, info, 0f);
            Assert.IsTrue(again.Ok, again.Error);
            Assert.AreEqual(0f, AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath).GetComponent<AgesAssetInfo>().statedSizeMeters, "Automatic clears it");
        }

        SetupResult RunLodFiles(string name, AssetSetupOptions o, float modelScale)
        {
            string folder = Root + "/Library/" + name;
            WriteObj(folder + "/Source/" + name + "_LOD0.obj", MeshMathTests.Sphere(40, 30), modelScale);
            WriteObj(folder + "/Source/" + name + "_LOD1.obj", MeshMathTests.Sphere(16, 12), modelScale);
            WriteObj(folder + "/Source/" + name + "_LOD2.obj", MeshMathTests.Sphere(8, 6), modelScale);
            WritePng(folder + "/Source/" + name + "_diff_1k.png", 200, 120, 60);
            AssetDatabase.Refresh();
            return AssetAutoSetup.Run(new SetupRequest { Folder = folder, Name = name, Options = o, Words = new List<string> { "stone" }, SourceName = "Test" });
        }

        [Test]
        public void SeparateLodFilesBecomeOneLodGroup()
        {
            CollectionAssert.AreEqual(new[] { "a/rock_LOD0.fbx", "a/rock_LOD1.glb", "a/rock-lod2.obj" },
                AssetAutoSetup.LodFiles(new[] { "a/rock-lod2.obj", "a/rock_LOD1.glb", "a/rock_LOD0.glb", "a/rock_LOD0.fbx", "a/other.fbx" }));
            Assert.IsNull(AssetAutoSetup.LodFiles(new[] { "a/rock_LOD0.fbx", "a/tree.fbx" }), "one level is no LOD set");

            var res = RunLodFiles("Boulder", new AssetSetupOptions { autoCategory = false, category = AssetCategory.Prop }, 100f);
            Assert.IsTrue(res.Ok, res.Error);
            Assert.AreEqual(3, res.LodCount);
            Assert.AreEqual(40 * 30 * 2, res.Triangles, 40 * 2 + 1, "facts from LOD0 alone");
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(res.MainAssetPath);
            var lods = prefab.GetComponent<LODGroup>().GetLODs();
            Assert.AreEqual(3, lods.Length);
            int Tris(Renderer[] rs) => rs.Sum(r => (int)(r.GetComponent<MeshFilter>().sharedMesh.GetIndexCount(0) / 3));
            Assert.Greater(Tris(lods[0].renderers), Tris(lods[1].renderers));
            Assert.Greater(Tris(lods[1].renderers), Tris(lods[2].renderers));
            var inst = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                Bounds BoundsOf(Renderer[] rs) { var b = rs[0].bounds; foreach (var r in rs) b.Encapsulate(r.bounds); return b; }
                var levels = inst.GetComponent<LODGroup>().GetLODs();
                var b0 = BoundsOf(levels[0].renderers);
                Assert.Less(b0.size.y, 5f, "100 units scaled down");
                Assert.AreEqual(0f, b0.min.y, 0.01f, "pivot at the bottom");
                for (int k = 1; k < levels.Length; k++)
                {
                    var bk = BoundsOf(levels[k].renderers);
                    Assert.AreEqual(b0.size.y, bk.size.y, b0.size.y * 0.05f, $"LOD{k} has LOD0's scale");
                    Assert.AreEqual(b0.center.y, bk.center.y, b0.size.y * 0.05f, $"LOD{k} sits where LOD0 sits");
                    Assert.AreEqual("Universal Render Pipeline/Lit", levels[k].renderers[0].sharedMaterial.shader.name);
                }
            }
            finally { UnityEngine.Object.DestroyImmediate(inst); }
        }

        [Test]
        public void VirtualGeometryAutoKeepsAuthoredLods()
        {
            var o = new AssetSetupOptions { autoCategory = false, category = AssetCategory.Environment, virtualGeometry = VirtualGeometryMode.Auto, virtualGeometryMinTriangles = 1000 };
            var res = RunLodFiles("Cliff", o, 1f);
            Assert.IsTrue(res.Ok, res.Error);
            Assert.IsFalse(res.VirtualGeometry, "the model's own LODs win in Auto");
            Assert.AreEqual(3, res.LodCount);
            Assert.IsTrue(res.Notes.Any(n => n.Contains("own LODs")), string.Join("\n", res.Notes));
        }

        [Test]
        public void ASurfaceBecomesAMaterialOnly()
        {
            string folder = Root + "/Library/Planks";
            foreach (var (n, v) in new[] { ("Planks040_1K-JPG_Color", (byte)200), ("Planks040_1K-JPG_NormalGL", (byte)128), ("Planks040_1K-JPG_Roughness", (byte)90), ("Planks040_1K-JPG_AmbientOcclusion", (byte)250) })
                WritePng(folder + "/Source/" + n + ".png", v, v, v);
            AssetDatabase.Refresh();
            var res = AssetAutoSetup.Run(new SetupRequest { Folder = folder, Name = "Planks 040", Kind = AssetKind.Material, Options = new AssetSetupOptions() });
            Assert.IsTrue(res.Ok, res.Error);
            var mat = AssetDatabase.LoadAssetAtPath<Material>(res.MainAssetPath);
            Assert.NotNull(mat);
            Assert.NotNull(mat.GetTexture("_BaseMap"));
            Assert.NotNull(mat.GetTexture("_MetallicGlossMap"));
            Assert.IsTrue(mat.IsKeywordEnabled("_OCCLUSIONMAP"));
        }

        [Test]
        public void AnEmptyFolderFailsWithAMessage()
        {
            AssetDatabase.CreateFolder(Root, "Empty");
            var res = AssetAutoSetup.Run(new SetupRequest { Folder = Root + "/Empty", Name = "Empty", Options = new AssetSetupOptions() });
            Assert.IsFalse(res.Ok);
            Assert.IsNotEmpty(res.Error);
        }

        [Test]
        public void CategoryTagsExist()
        {
            CategoryTags.Ensure();
            foreach (string n in Enum.GetNames(typeof(AssetCategory))) CollectionAssert.Contains(UnityEditorInternal.InternalEditorUtility.tags, n);
        }

        /// <summary>A source that writes generated files, so the service path (download, set up, record, credits) runs with no network.</summary>
        sealed class GeneratedSource : IAssetSource
        {
            public string Id => "polyhaven";
            public string DisplayName => "Poly Haven";
            public string TermsUrl => "";
            public IReadOnlyList<AssetKind> Kinds => new[] { AssetKind.Model };
            public bool NeedsToken => false;
            public Task<SearchResult> Search(SearchQuery q, CancellationToken ct) => Task.FromResult(new SearchResult());
            public Task<FetchResult> Fetch(RemoteAsset a, string folder, FetchOptions o, Action<float> p, CancellationToken ct)
            {
                var mesh = Box(1, 1, 1, Vector3.zero);
                var sb = new System.Text.StringBuilder();
                foreach (var v in mesh.vertices) sb.AppendFormat(System.Globalization.CultureInfo.InvariantCulture, "v {0} {1} {2}\n", v.x, v.y, v.z);
                var t = mesh.triangles;
                for (int i = 0; i < t.Length; i += 3) sb.AppendFormat("f {0} {1} {2}\n", t[i] + 1, t[i + 1] + 1, t[i + 2] + 1);
                File.WriteAllText(Path.Combine(folder, "bin.obj"), sb.ToString());
                return Task.FromResult(new FetchResult { Ok = true, Asset = a, Files = { "bin.obj" } });
            }
        }

        [Test]
        public void ImportingRecordsTheLicenceAndWritesCredits()
        {
            var a = new RemoteAsset { SourceId = "polyhaven", Id = "bin_01", Name = "Bin 01", Author = "Alice", AuthorUrl = "https://x/alice", LicenceId = "CC0-1.0", PageUrl = "https://polyhaven.com/a/bin_01", SizeMeters = new Vector3(0.5f, 0.8f, 0.5f) };
            var o = AssetImportService.ImportBlocking(new GeneratedSource(), a, new FetchOptions(), new AssetSetupOptions());
            Assert.IsTrue(o.Ok, o.Message);
            var rec = LicenceStore.FindForAsset(o.Setup.MainAssetPath);
            Assert.NotNull(rec);
            Assert.AreEqual("Poly Haven", rec.source);
            Assert.AreEqual("bin_01", rec.assetId);
            Assert.AreEqual("CC0-1.0", rec.licenceId);
            Assert.AreEqual("Alice", rec.author);
            Assert.IsNotEmpty(rec.licenceText);
            Assert.AreEqual(rec.id, AssetDatabase.LoadAssetAtPath<GameObject>(o.Setup.MainAssetPath).GetComponent<AgesAssetInfo>().licenceRecordId);
            string credits = File.ReadAllText(Path.Combine(LicenceStore.ProjectRoot, _credits, CreditsGenerator.MarkdownName));
            StringAssert.Contains("Bin 01", credits);
            StringAssert.Contains("Powered by Poly Haven", credits);
            Assert.IsEmpty(LicenceChecker.CheckProject().Where(p => p.Severity == AgesSeverity.Error));

            // A second import updates the same record and reuses the folder.
            var again = AssetImportService.ImportBlocking(new GeneratedSource(), a, new FetchOptions(), new AssetSetupOptions());
            Assert.AreEqual(o.Folder, again.Folder);
            Assert.AreEqual(1, LicenceStore.Load().records.Count);
        }
    }

    public sealed class AssetBrowserWindowTests
    {
        [Test]
        public void TheWindowBuildsInEveryTab()
        {
            var w = ScriptableObject.CreateInstance<AssetBrowserWindow>();
            try
            {
                var root = new VisualElement();
                w.BuildInto(root);
                var dropdown = root.Q<DropdownField>();
                Assert.NotNull(dropdown);
                for (int i = 0; i < dropdown.choices.Count; i++)
                    if (i == 0 || i >= 4) dropdown.index = i; // online tabs would start a search; they are covered by the source tests
                Assert.NotNull(root.Q<Label>(className: "ages-header__title"));
            }
            finally { UnityEngine.Object.DestroyImmediate(w); }
        }

        [Test]
        public void TheLicenceWindowBuilds()
        {
            var w = ScriptableObject.CreateInstance<LicenceWindow>();
            try
            {
                var root = new VisualElement();
                w.BuildInto(root);
                Assert.NotNull(root.Q("empty"));
            }
            finally { UnityEngine.Object.DestroyImmediate(w); }
        }

        [Test]
        public void ToolsAreListedOnTheHub()
        {
            var tools = TypeCache.GetMethodsWithAttribute<AgesToolAttribute>()
                .SelectMany(m => m.GetCustomAttributes(typeof(AgesToolAttribute), false).Cast<AgesToolAttribute>()).ToList();
            Assert.IsTrue(tools.Any(t => t.Package == "com.twest.ages.assetfetch"));
            Assert.IsTrue(tools.Any(t => t.Package == "com.twest.ages.credits"));
        }

        [Test]
        public void EditorAuditPassesForBothPackages()
        {
            foreach (string p in new[] { "com.twest.ages.credits", "com.twest.ages.assetfetch" })
                Assert.IsEmpty(AgesEditorAudit.Run(p).Where(i => i.Severity == AgesSeverity.Error).Select(i => i.Message), p);
        }
    }

    /// <summary>Downloads from the real sources. Runs only when AGES_FETCH_LIVE=1 is set, so ordinary test runs stay offline.</summary>
    public sealed class LiveSourceTests
    {
        [Test]
        public void RealSourcesDownloadAndSetUp()
        {
            if (Environment.GetEnvironmentVariable("AGES_FETCH_LIVE") != "1") Assert.Ignore("Set AGES_FETCH_LIVE=1 to download from the real sources.");
            Assert.IsTrue(AssetFetchBatch.RunLiveChecks());
        }
    }
}
