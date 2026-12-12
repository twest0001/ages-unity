// Batch-mode check of the raster/resolve split (needs graphics):
//   -executeMethod VirtualGeometry.Raster.VGSplitValidation.Run   (without -quit)
// A stand-in screen-space shadow pass runs between VG raster and VG resolve. VG surfaces must receive it exactly like
// ordinary URP Lit meshes, which also proves VG depth reaches the prepass _CameraDepthTexture.
using System;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.Raster
{
    public static class VGSplitValidation
    {
        const int W = 1920, H = 1080;
        static int s_Failures, s_Errors;

        sealed class ScreenShadowPass : ScriptableRenderPass
        {
            static readonly int Map = Shader.PropertyToID("_ScreenSpaceShadowmapTexture");
            public Material Material;
            sealed class Data { public Material Material; }

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frameData)
            {
                var resources = frameData.Get<UniversalResourceData>();
                var camera = frameData.Get<UniversalCameraData>();
                var desc = camera.cameraTargetDescriptor;
                var map = rg.CreateTexture(new TextureDesc(desc.width, desc.height) { name = "Test screen shadows", format = GraphicsFormat.R8_UNorm });
                using var builder = rg.AddRasterRenderPass<Data>("Test screen shadows", out var data);
                data.Material = Material;
                builder.SetRenderAttachment(map, 0, AccessFlags.Write);
                builder.UseTexture(resources.cameraDepthTexture, AccessFlags.Read);
                builder.AllowGlobalStateModification(true);
                builder.AllowPassCulling(false);
                builder.SetGlobalTextureAfterPass(map, Map);
                builder.SetRenderFunc(static (Data d, RasterGraphContext c) =>
                {
                    c.cmd.DrawProcedural(Matrix4x4.identity, d.Material, 0, MeshTopology.Triangles, 3, 1);
                    // The keyword contract of URP's own screen-space shadows.
                    CoreUtils.SetKeyword(c.cmd, "_MAIN_LIGHT_SHADOWS", false);
                    CoreUtils.SetKeyword(c.cmd, "_MAIN_LIGHT_SHADOWS_CASCADE", false);
                    CoreUtils.SetKeyword(c.cmd, "_MAIN_LIGHT_SHADOWS_SCREEN", true);
                });
            }
        }

        public static void Run()
        {
            Application.logMessageReceived += OnLog;
            ShaderUtil.allowAsyncCompilation = false;
            try { Test(); }
            catch (Exception e) { Debug.LogException(e); s_Failures++; }
            Shader.DisableKeyword("_MAIN_LIGHT_SHADOWS_SCREEN");
            Debug.Log($"VG-RESULT failures={s_Failures}");
            VirtualGeometry.EditorTools.VGValidationExit.Exit("VGSplitValidation", s_Failures == 0 ? 0 : 1);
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
            for (int i = 0; i < 2; i++) RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
            var request = AsyncGPUReadback.Request(rt, 0, TextureFormat.RGBAFloat);
            request.WaitForCompletion();
            return request.GetData<Color>().ToArray();
        }

        static float Luminance(Color c) => 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;

        // Pixels in one half of the image that are clearly darker in a than in b.
        static int Darker(Color[] a, Color[] b, bool leftHalf)
        {
            int n = 0;
            for (int y = 0; y < H; y++)
                for (int x = leftHalf ? 0 : W / 2; x < (leftHalf ? W / 2 : W); x++)
                    if (Luminance(a[y * W + x]) < Luminance(b[y * W + x]) - 0.08f) n++;
            return n;
        }

        static void Test()
        {
            EditorSceneManager.OpenScene("Assets/VGSamples/TestScene/VGTestScene.unity");
            var scene = UnityEngine.Object.FindAnyObjectByType<VGTestScene>();
            var camera = Camera.main;
            var rt = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            scene.Build();
            // No ordinary geometry behind the rocks, so only VG's own depth can mark a VG pixel as a surface.
            foreach (var r in UnityEngine.Object.FindObjectsByType<MeshRenderer>())
                if (r.name != "fallback") r.enabled = false;
            camera.transform.SetPositionAndRotation(new Vector3(1.5f, 6f, -134f),
                Quaternion.LookRotation(new Vector3(0f, 0.3f, -123f) - new Vector3(1.5f, 6f, -134f)));

            var pass = new ScreenShadowPass
            {
                renderPassEvent = RenderPassEvent.AfterRenderingPrePasses + 1, // enqueued before the features, so one later than VG raster
                Material = new Material(Shader.Find("Hidden/VGSamples/TestScreenShadow")),
            };
            pass.ConfigureInput(ScriptableRenderPassInput.Depth); // forces URP's depth prepass
            void Enqueue(ScriptableRenderContext context, Camera c)
            {
                if (c == camera) c.GetUniversalAdditionalCameraData().scriptableRenderer.EnqueuePass(pass);
            }

            var images = new Color[2, 2][];
            foreach (bool vg in new[] { true, false })
            {
                scene.SetVirtualGeometry(vg);
                images[vg ? 0 : 1, 0] = Render(camera, rt);
                RenderPipelineManager.beginCameraRendering += Enqueue;
                images[vg ? 0 : 1, 1] = Render(camera, rt);
                RenderPipelineManager.beginCameraRendering -= Enqueue;
                Shader.DisableKeyword("_MAIN_LIGHT_SHADOWS_SCREEN");
            }

            int vgLeft = Darker(images[0, 1], images[0, 0], true), vgRight = Darker(images[0, 1], images[0, 0], false);
            int refLeft = Darker(images[1, 1], images[1, 0], true);
            int missed = Darker(images[0, 1], images[1, 1], true), extra = Darker(images[1, 1], images[0, 1], true);
            Debug.Log($"VG split: screen shadow darkens left/right {vgLeft}/{vgRight} px with VG, {refLeft} left with ordinary meshes; left half VG vs ordinary darker/lighter {missed}/{extra}");
            Check(refLeft > W * H / 10 && vgLeft > refLeft * 0.9f && extra < W * H / 200 && missed < W * H / 200,
                $"VG surfaces receive a screen-space shadow pass between raster and resolve: {vgLeft} px (ordinary meshes {refLeft}), {extra} px left unshadowed");
            Check(vgRight < W * H / 500, $"right half unchanged by the left-half screen shadow: {vgRight} px darker");
            rt.Release();
            Check(s_Errors == 0, $"{s_Errors} errors logged");
        }
    }
}
