// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Geometry.Samples
{
    /// <summary>
    /// A self-running demo scene. It builds itself from primitives at start; Step() advances
    /// it by a fixed time so that tests and recordings are repeatable.
    /// </summary>
    public abstract class GeometryDemo : MonoBehaviour
    {
        [Tooltip("The recorder or a test calls Step() itself.")]
        public bool manualStep;
        public Material[] materials;
        public Material capMaterial, wireMaterial, overlayMaterial;

        /// <summary>Set before loading a scene so its demo never steps by itself.</summary>
        public static bool StartManual;

        bool _built;
        readonly List<Mesh> _meshes = new List<Mesh>();

        public float Elapsed { get; private set; }

        void Awake()
        {
            if (StartManual) manualStep = true;
        }

        void Start() => EnsureBuilt();

        void Update()
        {
            if (!manualStep) Step(Time.deltaTime);
        }

        public void EnsureBuilt()
        {
            if (_built) return;
            _built = true;
            Build();
        }

        public void Step(float dt)
        {
            EnsureBuilt();
            Elapsed += dt;
            Tick(dt);
        }

        protected abstract void Build();
        protected abstract void Tick(float dt);

        protected virtual void OnDestroy()
        {
            foreach (var mesh in _meshes)
                if (mesh != null) Destroy(mesh);
            _meshes.Clear();
        }

        /// <summary>A mesh destroyed with the demo.</summary>
        protected Mesh Own(Mesh mesh)
        {
            _meshes.Add(mesh);
            return mesh;
        }

        protected MeshRenderer Show(string name, Mesh mesh, Vector3 position, params Material[] with)
        {
            var go = new GameObject(name, typeof(MeshFilter), typeof(MeshRenderer));
            go.transform.SetParent(transform, false);
            go.transform.localPosition = position;
            go.GetComponent<MeshFilter>().sharedMesh = mesh;
            var renderer = go.GetComponent<MeshRenderer>();
            renderer.sharedMaterials = with;
            return renderer;
        }

        protected TextMesh Label(string text, Vector3 position, float height = 0.16f)
        {
            var go = new GameObject("Label");
            go.transform.SetParent(transform, false);
            go.transform.localPosition = position;
            var label = go.AddComponent<TextMesh>();
            var font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            label.font = font;
            go.GetComponent<MeshRenderer>().sharedMaterial = font.material;
            label.fontSize = 72;
            label.characterSize = height * 10f / 72f;
            label.anchor = TextAnchor.MiddleCenter;
            label.alignment = TextAlignment.Center;
            label.color = new Color(0.93f, 0.94f, 0.96f);
            label.text = text;
            var camera = Camera.main;
            if (camera != null) go.transform.rotation = camera.transform.rotation;
            return label;
        }

        /// <summary>The unique edges of a triangle mesh, as a line mesh.</summary>
        protected static void Wireframe(Mesh source, Mesh into, bool uvSpace = false)
        {
            var vertices = source.vertices;
            if (uvSpace)
            {
                var uvs = source.uv;
                for (int i = 0; i < vertices.Length && i < uvs.Length; i++) vertices[i] = new Vector3(uvs[i].x - 0.5f, uvs[i].y - 0.5f, 0);
            }
            var edges = new HashSet<long>();
            var lines = new List<int>();
            for (int s = 0; s < source.subMeshCount; s++)
            {
                var t = source.GetTriangles(s);
                for (int i = 0; i < t.Length; i++)
                {
                    int a = t[i], b = t[i % 3 == 2 ? i - 2 : i + 1];
                    if (edges.Add(a < b ? ((long)a << 32) | (uint)b : ((long)b << 32) | (uint)a))
                    {
                        lines.Add(a);
                        lines.Add(b);
                    }
                }
            }
            into.Clear();
            into.indexFormat = IndexFormat.UInt32;
            into.SetVertices(vertices);
            into.SetIndices(lines, MeshTopology.Lines, 0);
        }

        /// <summary>A lumpy rock: a box sphere pushed in and out by noise (about 12·steps² triangles).</summary>
        public static Mesh Rock(int steps, float radius, uint seed)
        {
            Mesh mesh;
            using (var sphere = AgesMesh.Primitive(PrimitiveKind.BoxSphere, new Vector3(radius, 0, 0), new Vector3Int(steps, steps, steps)))
                mesh = sphere.ToMesh();
            var vertices = mesh.vertices;
            var offset = new float3(seed * 1.7f, seed * 3.1f, seed * 0.9f);
            for (int i = 0; i < vertices.Length; i++)
            {
                float3 p = vertices[i] / radius;
                float bumps = 0.30f * noise.snoise(p * 1.3f + offset) + 0.12f * noise.snoise(p * 3.1f + offset) +
                              0.045f * noise.snoise(p * 7.7f + offset) + 0.015f * noise.snoise(p * 19f + offset);
                vertices[i] = p * radius * (1 + bumps);
            }
            mesh.vertices = vertices;
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            mesh.name = "Rock";
            // Welding on import joins the cube-face seams; the library's normals smooth over them.
            using (var welded = AgesMesh.FromMesh(mesh))
            {
                using (var normals = AgesGeometry.Normals(welded, GeometryDefaults.Normals(NormalsMode.PerVertex)))
                    normals.Execute().ThrowIfFailed();
                welded.ToMesh(mesh);
            }
            return mesh;
        }
    }
}
