// Batch-mode render check of the automatic setup (needs graphics, no -quit):
//   -executeMethod VirtualGeometry.EditorTools.VGAutoRenderValidation.Run
// Builds a two-material mesh, a nested prefab and a scene, converts them with the automatic setup, enters Play mode,
// and checks a captured frame: VG draws, both material slots show their own colors, and the frame matches the ordinary-mesh frame.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using VirtualGeometry.Raster;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.EditorTools
{
    public static class VGAutoRenderValidation
    {
        const string Folder = "Assets/AGES/VGAutoCheck";
        const int W = 960, H = 540;
        static int s_Failures, s_Frames;
        static string s_ScenePath;
        static readonly string s_Out = Path.GetFullPath("Captures");
        static RenderTexture s_Target;
        static Texture2D s_On;
        static (int red, int blue, int green) s_OnCounts;
        static int s_OffAt = int.MaxValue;
        static bool s_Options;
        static EnterPlayModeOptions s_OptionValues;
        static readonly System.Diagnostics.Stopwatch s_Watch = new System.Diagnostics.Stopwatch();

        static void Check(bool ok, string text)
        {
            if (ok) Debug.Log("VG-PASS " + text);
            else { s_Failures++; Debug.LogError("VG-FAIL " + text); }
        }

        static void Finish()
        {
            Debug.Log($"VG-RESULT failures={s_Failures}");
            VGValidationExit.Exit("VGAutoRenderValidation", s_Failures == 0 ? 0 : 1);
        }

        public static void Run()
        {
            ShaderUtil.allowAsyncCompilation = false;
            try
            {
                Build();
                Directory.CreateDirectory(s_Out);
                s_Options = EditorSettings.enterPlayModeOptionsEnabled;
                s_OptionValues = EditorSettings.enterPlayModeOptions;
                EditorSettings.enterPlayModeOptionsEnabled = true;
                EditorSettings.enterPlayModeOptions = EnterPlayModeOptions.DisableDomainReload;
                s_Watch.Start();
                EditorApplication.update += Tick;
                EditorApplication.EnterPlaymode();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                s_Failures++;
                Finish();
            }
        }

        static Mesh TwoMaterialSphere()
        {
            const int rings = 40, segments = 64;
            var v = new List<Vector3>();
            for (int r = 0; r <= rings; r++)
                for (int s = 0; s <= segments; s++)
                {
                    float a = Mathf.PI * r / rings, b = 2 * Mathf.PI * s / segments;
                    v.Add(new Vector3(Mathf.Sin(a) * Mathf.Cos(b), Mathf.Cos(a), Mathf.Sin(a) * Mathf.Sin(b)) * 0.5f);
                }
            var top = new List<int>();
            var bottom = new List<int>();
            for (int r = 0; r < rings; r++)
                for (int s = 0; s < segments; s++)
                {
                    int i = r * (segments + 1) + s, j = i + segments + 1;
                    var list = r < rings / 2 ? top : bottom;
                    list.AddRange(new[] { i, j, i + 1, i + 1, j, j + 1 });
                }
            var m = new Mesh { name = "TwoMaterialSphere", indexFormat = IndexFormat.UInt32, subMeshCount = 2 };
            m.SetVertices(v);
            m.SetNormals(v.Select(p => p.normalized).ToList());
            m.SetTriangles(top, 0);
            m.SetTriangles(bottom, 1);
            return m;
        }

        static Material Lit(string name, Color c)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            m.SetColor("_BaseColor", c);
            m.SetFloat("_Smoothness", 0.2f);
            AssetDatabase.CreateAsset(m, $"{Folder}/{name}.mat");
            return m;
        }

        static GameObject Sphere(string name, Mesh mesh, params Material[] mats)
        {
            var go = new GameObject(name) { isStatic = true };
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterials = mats;
            return go;
        }

        static void Build()
        {
            if (AssetDatabase.IsValidFolder(Folder)) AssetDatabase.DeleteAsset(Folder);
            AgesPaths.Ensure(Folder);
            var mesh = TwoMaterialSphere();
            AssetDatabase.CreateAsset(mesh, Folder + "/TwoMaterialSphere.asset");
            var red = Lit("Red", new Color(0.9f, 0.1f, 0.1f));
            var blue = Lit("Blue", new Color(0.1f, 0.2f, 0.9f));
            var green = Lit("Green", new Color(0.1f, 0.8f, 0.2f));
            VGProjectSettings.instance.minTriangles = 500;
            VGProjectSettings.instance.staticOnly = true;

            // Prefabs: inner = a two-material sphere; outer = the inner prefab (nested) and a green sphere of its own.
            var innerRoot = Sphere("Inner", mesh, red, blue);
            string innerPath = Folder + "/Inner.prefab";
            PrefabUtility.SaveAsPrefabAsset(innerRoot, innerPath);
            UnityEngine.Object.DestroyImmediate(innerRoot);
            var outerRoot = new GameObject("Outer") { isStatic = true };
            var nested = (GameObject)PrefabUtility.InstantiatePrefab(AssetDatabase.LoadAssetAtPath<GameObject>(innerPath), outerRoot.transform);
            nested.transform.localPosition = new Vector3(-1.6f, 0, 0);
            var own = Sphere("Green", mesh, green);
            own.transform.SetParent(outerRoot.transform);
            own.transform.localPosition = new Vector3(1.6f, 0, 0);
            string outerPath = Folder + "/Outer.prefab";
            PrefabUtility.SaveAsPrefabAsset(outerRoot, outerPath);
            UnityEngine.Object.DestroyImmediate(outerRoot);

            // Scene: the outer prefab, and a plain two-material sphere above it; ground, light, camera.
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var instance = (GameObject)PrefabUtility.InstantiatePrefab(AssetDatabase.LoadAssetAtPath<GameObject>(outerPath));
            var plain = Sphere("Plain", mesh, red, blue);
            plain.transform.position = new Vector3(0, 1.4f, 0);
            var cam = new GameObject("Main Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            cam.transform.position = new Vector3(0, 0.6f, -6f);
            cam.transform.LookAt(new Vector3(0, 0.6f, 0));
            cam.fieldOfView = 45;
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = new Color(0.12f, 0.12f, 0.12f);
            var light = new GameObject("Sun").AddComponent<Light>();
            light.type = LightType.Directional;
            light.transform.rotation = Quaternion.Euler(30, -20, 0);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.4f, 0.4f, 0.45f);

            // The automatic setup, as the window runs it for the whole project (here limited to the check's own prefabs).
            Check(VGFeatureSetup.Install(), "renderer feature added to the active URP renderer");
            Check(VGFeatureSetup.IsInstalled(), "renderer feature is installed and enabled");
            var result = new VGResult();
            VGJobs.RunNow(VGAuto.ForEachProjectPrefab(true, result, null, new List<string> { outerPath, innerPath }));
            VGJobs.RunNow(VGAuto.ConvertScene(scene, result));
            Debug.Log("[ages:vg] " + result.Summary());
            var renderers = VGAuto.Renderers(scene).ToList();
            Check(renderers.Count == 3, $"scene has 3 VG renderers (two from the prefab, one plain object): {renderers.Count}");
            Check(renderers.Count(r => r.slotMaterials.Length == 1) == 2, "both two-material objects have a second material slot");
            Check(!PrefabUtility.GetObjectOverrides(instance).Any(o => o.instanceObject is VirtualGeometryRenderer), "the prefab instance has no overrides: its renderers come from the prefab asset");
            s_ScenePath = Folder + "/AutoCheck.unity";
            EditorSceneManager.SaveScene(scene, s_ScenePath);
        }

        static Texture2D Capture(string name)
        {
            var cam = Camera.main;
            var rt = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            cam.targetTexture = null;
            RenderPipeline.SubmitRenderRequest(cam, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
            var prev = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(W, H, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, W, H), 0, 0);
            tex.Apply();
            RenderTexture.active = prev;
            rt.Release();
            cam.targetTexture = s_Target;
            File.WriteAllBytes(Path.Combine(s_Out, name + ".png"), tex.EncodeToPNG());
            Debug.Log("VG-CAPTURE " + Path.Combine(s_Out, name + ".png"));
            return tex;
        }

        static (int red, int blue, int green) Count(Texture2D t)
        {
            int r = 0, b = 0, g = 0;
            foreach (var p in t.GetPixels32())
            {
                if (p.r > 90 && p.r > p.g * 2 && p.r > p.b * 2) r++;
                else if (p.b > 90 && p.b > p.r * 2 && p.b > p.g * 1.3f) b++;
                else if (p.g > 90 && p.g > p.r * 2 && p.g > p.b * 1.5f) g++;
            }
            return (r, b, g);
        }

        static void Tick()
        {
            try
            {
                if (s_Watch.Elapsed.TotalMinutes > 6) { Check(false, "timed out"); End(); return; }
                if (!EditorApplication.isPlaying) return;
                EditorApplication.QueuePlayerLoopUpdate();
                if (Camera.main != null && s_Target == null)
                {
                    // A camera with a target texture renders every frame in batch mode, which registers the instances with the GPU scene.
                    s_Target = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
                    Camera.main.targetTexture = s_Target;
                }
                if (Camera.main == null || VGScene.InstanceCount == 0) { if (++s_Frames > 600) { Check(false, "no VG instances registered in Play mode"); End(); } return; }
                s_Frames++;
                if (s_On == null) CaptureOn(); else if (s_Frames >= s_OffAt) CaptureOffAndCompare();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                s_Failures++;
                End();
            }
        }

        static void CaptureOn()
        {
            {
                if (s_Frames < 40) return;
                var fallbacks = UnityEngine.Object.FindObjectsByType<VirtualGeometryRenderer>(FindObjectsInactive.Include).Select(r => r.fallbackRenderer).ToList();
                Check(VGScene.InstanceCount == 3, $"3 instances registered with the VG scene: {VGScene.InstanceCount}");
                VGScene.Enabled = true;
                var on = Capture("auto_setup_vg_on");
                var stats = VGGpuRaster.Stats;
                Check(stats.SwTriangles + stats.HwTriangles > 0, $"VG rasterised {stats.SwTriangles + stats.HwTriangles} triangles");
                Check(fallbacks.All(f => f != null && !f.enabled), "the ordinary mesh renderers are off while VG draws");
                var c = Count(on);
                Debug.Log($"VG colors (VG on): red={c.red} blue={c.blue} green={c.green}");
                Check(c.red > 500 && c.blue > 500 && c.green > 500, "each material slot shows its own color (red top, blue bottom, green sphere)");

                s_On = on;
                s_OnCounts = c;
                VGScene.Enabled = false;
                s_OffAt = s_Frames + 10; // the renderers turn the ordinary meshes back on in LateUpdate of the next frames
            }
        }

        static void CaptureOffAndCompare()
        {
            {
                var on = s_On;
                var c = s_OnCounts;
                var off = Capture("auto_setup_vg_off");
                var d = Count(off);
                Debug.Log($"VG colors (ordinary meshes): red={d.red} blue={d.blue} green={d.green}");
                float diff = 0;
                foreach (var (a, b) in on.GetPixels32().Zip(off.GetPixels32(), (a, b) => (a, b))) diff += Mathf.Abs(a.r - b.r) + Mathf.Abs(a.g - b.g) + Mathf.Abs(a.b - b.b);
                float meanDiff = diff / (W * H * 3f);
                Check(meanDiff < 12f, $"the VG frame matches the ordinary-mesh frame (mean abs difference {meanDiff:F2} of 255)");
                Check(Mathf.Abs(c.red - d.red) < d.red * 0.25f + 200 && Mathf.Abs(c.blue - d.blue) < d.blue * 0.25f + 200, "red and blue coverage match the ordinary frame");
                End();
            }
        }

        static void End()
        {
            EditorApplication.update -= Tick;
            VGScene.Enabled = true;
            EditorApplication.ExitPlaymode();
            EditorSettings.enterPlayModeOptionsEnabled = s_Options;
            EditorSettings.enterPlayModeOptions = s_OptionValues;
            EditorApplication.delayCall += Finish;
        }
    }
}
