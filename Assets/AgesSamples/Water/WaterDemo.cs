// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The water approval scene: drops floaters on a schedule, draws the surface the
// library reports (the package has no renderer yet), measures and records.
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
        public MeshFilter surface;
        public Rect area = new Rect(-26f, -16f, 58f, 66f);
        public float cell = 0.3f;
        public Vector3 openWater, nearShore;
        public Floater[] floaters;

        int m_Frame = -30, m_Columns, m_Rows;
        NativeArray<Vector3> m_Points;
        NativeArray<AgesWaterSample> m_Samples;
        Vector3[] m_Vertices, m_Normals;
        Color[] m_Colors;
        Mesh m_Mesh;
        RenderTexture m_Target;
        Texture2D m_Pixels;
        float m_OpenMin = 1e9f, m_OpenMax = -1e9f, m_ShoreMin = 1e9f, m_ShoreMax = -1e9f;

        void Start()
        {
            Time.captureFramerate = Fps;
            Time.fixedDeltaTime = 1f / 60f;
            Finished = false;
            m_Columns = Mathf.RoundToInt(area.width / cell) + 1;
            m_Rows = Mathf.RoundToInt(area.height / cell) + 1;
            int n = m_Columns * m_Rows;
            m_Points = new NativeArray<Vector3>(n, Allocator.Persistent);
            m_Samples = new NativeArray<AgesWaterSample>(n, Allocator.Persistent);
            for (int r = 0; r < m_Rows; ++r)
                for (int c = 0; c < m_Columns; ++c)
                    m_Points[r * m_Columns + c] = new Vector3(area.x + c * cell, 0f, area.y + r * cell);
            m_Vertices = new Vector3[n];
            m_Normals = new Vector3[n];
            m_Colors = new Color[n];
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
            if (m_Points.IsCreated) m_Points.Dispose();
            if (m_Samples.IsCreated) m_Samples.Dispose();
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
            manager.QueryAsync(m_Points, m_Samples).Complete();
            if (m_Mesh == null) BuildMesh();
            for (int i = 0; i < m_Vertices.Length; ++i)
            {
                var s = m_Samples[i];
                var p = m_Points[i];
                bool wet = (s.flags & AgesWaterH.AGES_WATER_SAMPLE_HAS_BODY) != 0;
                m_Vertices[i] = new Vector3(p.x, wet ? s.surface_position.y : 0f, p.z);
                m_Normals[i] = wet ? new Vector3(s.normal.x, s.normal.y, s.normal.z) : Vector3.up;
                float flow = Mathf.Sqrt(s.velocity.x * s.velocity.x + s.velocity.z * s.velocity.z);
                m_Colors[i] = new Color(Mathf.Clamp01(s.depth / 4f), Mathf.Clamp01(flow / 3f), Mathf.Clamp01(0.5f + s.wave_height), 1f);
            }
            m_Mesh.vertices = m_Vertices;
            m_Mesh.normals = m_Normals;
            m_Mesh.colors = m_Colors;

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
            if (m_Frame >= 0 && RecordFolder != null) Capture();
            if (++m_Frame >= Seconds * Fps) Finish();
        }

        void BuildMesh()
        {
            var triangles = new List<int>();
            bool Wet(int i) => (m_Samples[i].flags & AgesWaterH.AGES_WATER_SAMPLE_HAS_BODY) != 0;
            for (int r = 0; r < m_Rows - 1; ++r)
                for (int c = 0; c < m_Columns - 1; ++c)
                {
                    int a = r * m_Columns + c, b = a + m_Columns, d = a + 1, e = b + 1;
                    if (Wet(a) && Wet(b) && Wet(d)) { triangles.Add(a); triangles.Add(b); triangles.Add(d); }
                    if (Wet(d) && Wet(b) && Wet(e)) { triangles.Add(d); triangles.Add(b); triangles.Add(e); }
                }
            m_Mesh = new Mesh { name = "Water surface", indexFormat = IndexFormat.UInt32 };
            for (int i = 0; i < m_Vertices.Length; ++i) m_Vertices[i] = m_Points[i];
            m_Mesh.vertices = m_Vertices;
            m_Mesh.triangles = triangles.ToArray();
            m_Mesh.bounds = new Bounds(Vector3.zero, new Vector3(200f, 20f, 200f));
            surface.sharedMesh = m_Mesh;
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
