// Per-pass GPU times of the test scene (needs graphics, Vulkan, Linux editor):
//   -executeMethod VirtualGeometry.Diagnostics.VGGpuTimingValidation.Run   (without -quit)
using System;
using System.Collections.Generic;
using System.Diagnostics;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.Diagnostics
{
    public static class VGGpuTimingValidation
    {
        const int W = 1920, H = 1080, Warmup = 10, Frames = 60;

        public static void Run()
        {
            bool ok = false;
            ShaderUtil.allowAsyncCompilation = false;
            try { ok = Test(); }
            catch (Exception e) { Debug.LogException(e); }
            Debug.Log($"VG-RESULT failures={(ok ? 0 : 1)}");
            VirtualGeometry.EditorTools.VGValidationExit.Exit("VGGpuTimingValidation", ok ? 0 : 1);
        }

        static bool Test()
        {
            EditorSceneManager.OpenScene("Assets/VGSamples/TestScene/VGTestScene.unity");
            var scene = UnityEngine.Object.FindAnyObjectByType<VGTestScene>();
            var camera = Camera.main;
            var rt = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            scene.Build();

            var wide = (camera.transform.position, camera.transform.rotation);
            var near = (new Vector3(1.5f, 6f, -134f), Quaternion.LookRotation(new Vector3(0f, 0.3f, -123f) - new Vector3(1.5f, 6f, -134f)));
            bool ok = true;
            using var timer = new VGGpuTimer(camera);
            foreach (var (view, pose) in new[] { ("wide", wide), ("near", near) })
            foreach (bool vg in new[] { true, false })
            {
                camera.transform.SetPositionAndRotation(pose.Item1, pose.Item2);
                scene.SetVirtualGeometry(vg);
                var order = new List<string>();
                var totals = new Dictionary<string, double>();
                var watch = new Stopwatch();
                int collected = 0;
                for (int i = -Warmup; i < Frames; i++)
                {
                    if (i == 0) watch.Start();
                    RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
                    AsyncGPUReadback.Request(rt, 0, 0, 1, 0, 1, 0, 1).WaitForCompletion(); // one pixel: wait for the GPU
                    if (i >= 0 && timer.Collect(order, totals)) collected++;
                }
                double wall = watch.Elapsed.TotalMilliseconds / Frames, sum = 0;
                foreach (var label in order)
                {
                    double ms = totals[label] / Mathf.Max(1, collected);
                    sum += ms;
                    Debug.Log($"VG gpu {view} VG {(vg ? "on" : "off")} | {label} | {ms:F3} ms");
                }
                bool good = collected == Frames && sum > 0.05 && sum < wall * 1.1;
                ok &= good;
                Debug.Log($"{(good ? "VG-PASS" : "VG-FAIL")} gpu {view} VG {(vg ? "on" : "off")}: timestamps total {sum:F3} ms, synchronized wall {wall:F3} ms ({collected}/{Frames} frames)");
            }
            rt.Release();
            return ok;
        }
    }
}
