// Batch-mode check of virtual-geometry shadows (needs graphics):
//   -executeMethod VirtualGeometry.Raster.VGShadowValidation.Run   (without -quit)
// Compares a near view of the test scene against full ordinary meshes, saves captures and logs synchronized frame times.
using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.Raster
{
    public static class VGShadowValidation
    {
        const string Folder = "Assets/VGSamples/TestScene";
        const int W = 1920, H = 1080, TimedFrames = 30;
        static int s_Failures, s_Errors;

        public static void Run()
        {
            Application.logMessageReceived += OnLog;
            ShaderUtil.allowAsyncCompilation = false;
            try { Test(); }
            catch (Exception e) { Debug.LogException(e); s_Failures++; }
            Debug.Log($"VG-RESULT failures={s_Failures}");
            VirtualGeometry.EditorTools.VGValidationExit.Exit("VGShadowValidation", s_Failures == 0 ? 0 : 1);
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

        static Color[] Render(Camera camera, RenderTexture rt)
        {
            RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
            var request = AsyncGPUReadback.Request(rt, 0, TextureFormat.RGBAFloat);
            request.WaitForCompletion();
            return request.GetData<Color>().ToArray();
        }

        static void Save(RenderTexture rt, string name)
        {
            var previous = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(W, H, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, W, H), 0, 0);
            RenderTexture.active = previous;
            File.WriteAllBytes($"{Folder}/Captures/{name}.png", tex.EncodeToPNG());
            UnityEngine.Object.DestroyImmediate(tex);
        }

        static double FrameMs(Camera camera, RenderTexture rt)
        {
            var watch = new Stopwatch();
            for (int i = -10; i < TimedFrames; i++)
            {
                if (i == 0) watch.Start();
                RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
                AsyncGPUReadback.Request(rt, 0, 0, 1, 0, 1, 0, 1).WaitForCompletion(); // one pixel: wait for the GPU
            }
            return watch.Elapsed.TotalMilliseconds / TimedFrames;
        }

        static float Luminance(Color c) => 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;

        // Pixels clearly darker / lighter than the full-mesh reference.
        static (int darker, int lighter) Compare(Color[] image, Color[] reference)
        {
            int darker = 0, lighter = 0;
            for (int i = 0; i < image.Length; i++)
            {
                float d = Luminance(image[i]) - Luminance(reference[i]);
                if (d < -0.08f) darker++;
                else if (d > 0.08f) lighter++;
            }
            return (darker, lighter);
        }

        static uint ShadowClusters()
        {
            var data = new uint[VGConstants.CounterWordCount];
            VGShadowPass.LastCounters.GetData(data);
            return data[VGConstants.CntHwTotal];
        }

        static void Test()
        {
            EditorSceneManager.OpenScene(Folder + "/VGTestScene.unity");
            var scene = UnityEngine.Object.FindAnyObjectByType<VGTestScene>();
            var camera = Camera.main;
            var feature = AssetDatabase.LoadAssetAtPath<ScriptableRendererData>("Assets/Settings/VG_URP_Renderer.asset")
                .rendererFeatures.OfType<VirtualGeometryRendererFeature>().First();
            bool castShadows = feature.castShadows;
            var rt = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            scene.Build();

            // mode 0: ordinary full meshes. 1: VG with the old coarse-proxy shadows. 2: VG with cluster shadows.
            void Mode(int mode)
            {
                scene.proxyShadows = mode == 1;
                feature.castShadows = mode == 2;
                scene.SetVirtualGeometry(mode != 0);
            }

            var wide = (camera.transform.position, camera.transform.rotation);
            var near = (new Vector3(1.5f, 6f, -134f), Quaternion.LookRotation(new Vector3(0f, 0.3f, -123f) - new Vector3(1.5f, 6f, -134f)));
            var names = new[] { "shadow_reference", "shadow_before", "shadow_after" };
            var labels = new[] { "ordinary meshes", "VG, proxy shadows", "VG, cluster shadows" };

            foreach (var (view, pose) in new[] { ("near", near), ("wide", wide) })
            {
                camera.transform.SetPositionAndRotation(pose.Item1, pose.Item2);
                var images = new Color[3][];
                for (int mode = 0; mode < 3; mode++)
                {
                    Mode(mode);
                    Render(camera, rt); Render(camera, rt); // warm-up
                    images[mode] = Render(camera, rt);
                    if (view == "near") Save(rt, names[mode]);
                    string extra = mode == 2 ? $", {ShadowClusters():N0} shadow clusters" : "";
                    Debug.Log($"VG shadow frame {view} {W}x{H} {labels[mode]}: {FrameMs(camera, rt):F2} ms{extra}");
                }
                var before = Compare(images[1], images[0]);
                var after = Compare(images[2], images[0]);
                Debug.Log($"VG shadow diff {view}: vs full meshes, darker/lighter px: proxy {before.darker}/{before.lighter}, cluster {after.darker}/{after.lighter}");
                if (view == "near")
                    Check(after.darker < before.darker / 2 && after.lighter < images[0].Length / 200,
                        $"near view: speck pixels {before.darker} -> {after.darker}; missing-shadow pixels {after.lighter}");
            }

            // The project uses one cascade; check that the atlas path with four also matches the full meshes.
            var asset = (UniversalRenderPipelineAsset)GraphicsSettings.currentRenderPipeline;
            int cascades = asset.shadowCascadeCount;
            camera.transform.SetPositionAndRotation(near.Item1, near.Item2);
            asset.shadowCascadeCount = 4;
            Mode(0);
            Render(camera, rt); Render(camera, rt);
            var reference4 = Render(camera, rt);
            Mode(2);
            Render(camera, rt); Render(camera, rt);
            var cluster4 = Compare(Render(camera, rt), reference4);
            asset.shadowCascadeCount = cascades;
            Check(cluster4.darker < W * H / 500 && cluster4.lighter < W * H / 200,
                $"4 cascades, near view: darker/lighter px vs full meshes {cluster4.darker}/{cluster4.lighter}");

            // Without any ordinary shadow caster URP would skip the shadow map; the feature's stand-in must keep it.
            camera.transform.SetPositionAndRotation(near.Item1, near.Item2);
            Mode(2);
            foreach (var r in UnityEngine.Object.FindObjectsByType<MeshRenderer>()) r.shadowCastingMode = ShadowCastingMode.Off;
            Render(camera, rt);
            var shadowed = Render(camera, rt);
            feature.castShadows = false;
            Render(camera, rt);
            var unshadowed = Render(camera, rt);
            int shadowPixels = Compare(shadowed, unshadowed).darker;
            Check(shadowPixels > 5000, $"VG-only casters: {shadowPixels} px are in virtual-geometry shadow");

            feature.castShadows = castShadows;
            rt.Release();
            Check(s_Errors == 0, $"{s_Errors} errors logged");
        }
    }
}
