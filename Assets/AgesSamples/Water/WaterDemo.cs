// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The water scene: drops floaters on a schedule on water drawn by the package's own
// renderer (AgesWaterSurface and AgesWaterRendererFeature), measures and records.
using System;
using System.Collections.Generic;
using System.IO;
using Ages.Water;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Samples.Water
{
    public sealed class WaterDemo : MonoBehaviour
    {
        public const int Fps = 30, Width = 1920, Height = 1080, Seconds = 28;

        /// <summary>Where frames go; null runs the scene without recording.</summary>
        public static string RecordFolder;
        public static bool Finished;
        public static string Report;
        public static bool Passed;

        [Serializable]
        public class Floater
        {
            public GameObject go;
            public float enterAt;
            public float expectedSubmerged = -1f; // <0: not checked
            public TextMesh label;
            [NonSerialized] public Vector3 start;
            [NonSerialized] public float sum, depthSum;
            [NonSerialized] public int samples;
        }

        public Camera view;
        public Vector3 openWater, nearShore;
        public Floater[] floaters;

        /// <summary>Set by the frame check: the share of the water area that does not look like the sky.</summary>
        public static float WaterPixelShare = -1f, WaterErrorShare = 1f;

        int m_Frame = -30;
        RenderTexture m_Target;
        Texture2D m_Pixels;
        float m_OpenMin = 1e9f, m_OpenMax = -1e9f, m_ShoreMin = 1e9f, m_ShoreMax = -1e9f;

        void Start()
        {
            Time.captureFramerate = Fps;
            Time.fixedDeltaTime = 1f / 60f;
            Finished = false;
            foreach (var f in floaters) { f.go.SetActive(false); if (f.label) f.label.gameObject.SetActive(false); }
            if (RecordFolder != null)
            {
                Directory.CreateDirectory(RecordFolder);
                m_Target = new RenderTexture(Width, Height, 32, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
                m_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            }
        }

        void OnDestroy()
        {
            Time.captureFramerate = 0;
            if (m_Target) m_Target.Release();
        }

        void Update()
        {
            float t = m_Frame / (float)Fps;
            foreach (var f in floaters)
                if (!f.go.activeSelf && m_Frame >= 0 && t >= f.enterAt)
                {
                    f.go.SetActive(true);
                    if (f.label) f.label.gameObject.SetActive(true);
                    f.start = f.go.transform.position;
                }
        }

        void LateUpdate()
        {
            var manager = AgesWaterManager.Instance;
            if (Finished || manager == null || !manager.IsReady || Time.fixedTime <= 0f) return;
            foreach (var f in floaters)
                if (f.label && f.go.activeSelf)
                {
                    f.label.transform.position = f.go.transform.position + Vector3.up * 1.6f;
                    f.label.transform.rotation = view.transform.rotation;
                }

            if (m_Frame >= 0 && m_Frame % Fps == 0)
                foreach (var f in floaters)
                    if (f.go.name == "Raft" && f.go.activeSelf && f.go.TryGetComponent<AgesBuoyancy>(out var raft))
                        Debug.Log($"[ages:water] raft t={m_Frame / Fps} y={f.go.transform.position.y:F2} up={f.go.transform.up.y:F2} submerged={raft.SubmergedFraction:F2}");
            if (m_Frame >= 0) Measure(manager);
            if (m_Frame == 20 * Fps) CheckWaterDrawn();
            if (m_Frame >= 0 && RecordFolder != null) Capture();
            if (++m_Frame >= Seconds * Fps) Finish();
        }

        void Measure(AgesWaterManager manager)
        {
            if (manager.TrySample(openWater, true, out var open))
            {
                m_OpenMin = Mathf.Min(m_OpenMin, open.surface_position.y);
                m_OpenMax = Mathf.Max(m_OpenMax, open.surface_position.y);
            }
            if (manager.TrySample(nearShore, true, out var shore))
            {
                m_ShoreMin = Mathf.Min(m_ShoreMin, shore.surface_position.y);
                m_ShoreMax = Mathf.Max(m_ShoreMax, shore.surface_position.y);
            }
            if (m_Frame < (Seconds - 6) * Fps) return;
            foreach (var f in floaters)
                if (f.go.activeSelf && f.go.TryGetComponent<AgesBuoyancy>(out var b))
                {
                    f.sum += b.SubmergedFraction;
                    f.samples++;
                    var p = f.go.transform.position;
                    if (manager.TrySample(p, true, out var at)) f.depthSum += at.surface_position.y - p.y;
                }
        }

        // The water is drawn by the renderer feature: render a small frame and count the
        // pixels in the water that are not the sky colour the camera clears to.
        void CheckWaterDrawn()
        {
            const int w = 960, h = 540;
            var target = new RenderTexture(w, h, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            var pixels = new Texture2D(w, h, TextureFormat.RGB24, false);
            RenderPipeline.SubmitRenderRequest(view, new RenderPipeline.StandardRequest { destination = target });
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            pixels.ReadPixels(new Rect(0, 0, w, h), 0, 0);
            RenderTexture.active = previous;
            var shot = Environment.GetEnvironmentVariable("AGES_SHOT");
            if (!string.IsNullOrEmpty(shot)) File.WriteAllBytes(shot, pixels.EncodeToPNG());
            var sky = view.backgroundColor;
            int water = 0, error = 0, total = 0;
            // The lower half of the picture is the lake, the shore and the river.
            for (int y = 10; y < h / 2 - 10; y += 3)
                for (int x = 0; x < w; x += 3)
                {
                    var c = pixels.GetPixel(x, y);
                    total++;
                    if (Mathf.Abs(c.r - sky.r) + Mathf.Abs(c.g - sky.g) + Mathf.Abs(c.b - sky.b) > 0.15f) water++;
                    if (c.r > 0.6f && c.b > 0.6f && c.g < 0.3f) error++; // the magenta of a shader that failed
                }
            WaterPixelShare = total > 0 ? water / (float)total : 0f;
            WaterErrorShare = total > 0 ? error / (float)total : 1f;
            Destroy(pixels);
            target.Release();
            Destroy(target);
        }

        void Capture()
        {
            var request = new RenderPipeline.StandardRequest { destination = m_Target };
            RenderPipeline.SubmitRenderRequest(view, request);
            var previous = RenderTexture.active;
            RenderTexture.active = m_Target;
            m_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = previous;
            File.WriteAllBytes(Path.Combine(RecordFolder, $"frame_{m_Frame:D5}.png"), m_Pixels.EncodeToPNG());
        }

        void Finish()
        {
            var lines = new List<string>();
            Passed = true;
            void Check(bool ok, string text)
            {
                Passed &= ok;
                lines.Add((ok ? "AGES-PASS" : "AGES-FAIL") + " water.demo | " + text);
            }
            Check(WaterPixelShare > 0.5f && WaterErrorShare < 0.02f,
                $"the renderer drew the water: {WaterPixelShare:P0} of the lower picture is not sky, {WaterErrorShare:P0} is error magenta");
            float open = m_OpenMax - m_OpenMin, shore = m_ShoreMax - m_ShoreMin;
            Check(open > 0.15f && shore < open * 0.5f, $"wave range: open water {open:F2} m, near shore {shore:F2} m");
            foreach (var f in floaters)
            {
                var p = f.go.transform.position;
                float submerged = f.samples > 0 ? f.sum / f.samples : 0f;
                float travelled = Vector2.Distance(new Vector2(p.x, p.z), new Vector2(f.start.x, f.start.z));
                float below = f.samples > 0 ? f.depthSum / f.samples : 0f; // centre under the surface, m
                bool finite = !float.IsNaN(p.x + p.y + p.z) && p.y > -6f && p.y < 8f;
                bool ok = finite && (f.expectedSubmerged < 0f || Mathf.Abs(submerged - f.expectedSubmerged) < 0.15f);
                if (f.go.name.StartsWith("River")) ok &= travelled > 8f;
                else if (f.go.name.StartsWith("Buoy") || f.go.name.StartsWith("Raft")) ok &= submerged > 0.05f && submerged < 0.9f && below < 0.45f;
                Check(ok, $"{f.go.name}: submerged {submerged:P0}" +
                          (f.expectedSubmerged < 0f ? "" : $" (expected {f.expectedSubmerged:P0})") +
                          $", moved {travelled:F1} m, centre {below:F2} m under the surface, y {p.y:F2}");
            }
            Report = string.Join("\n", lines);
            foreach (var l in lines) Debug.Log(l);
            Finished = true;
        }
    }
}
