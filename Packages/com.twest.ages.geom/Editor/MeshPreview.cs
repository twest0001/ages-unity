// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.UIElements;

namespace Ages.Geometry.EditorTools
{
    /// <summary>
    /// A 3D view of a mesh (drag to orbit, wheel to zoom), rendered into a texture so it
    /// is plain UI Toolkit, with wireframe and UV checker modes.
    /// </summary>
    internal sealed class MeshPreviewView : VisualElement, IDisposable
    {
        readonly Image _image = new Image { scaleMode = ScaleMode.StretchToFill };
        readonly Label _empty = new Label("Nothing to preview. Pick a target mesh.");

        PreviewRenderUtility _preview;
        Material _surface, _checker, _wire;
        Texture2D _checkerTexture, _rendered;
        Mesh _mesh, _wireMesh;
        Vector2 _orbit = new Vector2(30, -20);
        float _zoom = 1;
        bool _wireframe = true, _showChecker, _dragging;
        int _uvChannel;

        public bool Wireframe { get => _wireframe; set { _wireframe = value; Render(); } }
        public bool Checker { get => _showChecker; set { _showChecker = value; Render(); } }
        public int UvChannel { get => _uvChannel; set { _uvChannel = value; Render(); } }

        public MeshPreviewView()
        {
            AddToClassList("ages-geom-preview");
            _image.AddToClassList("ages-grow");
            _empty.AddToClassList("ages-empty");
            Add(_image);
            Add(_empty);
            RegisterCallback<GeometryChangedEvent>(_ => Render());
            RegisterCallback<PointerDownEvent>(e => { _dragging = true; this.CapturePointer(e.pointerId); });
            RegisterCallback<PointerUpEvent>(e => { _dragging = false; this.ReleasePointer(e.pointerId); });
            RegisterCallback<PointerMoveEvent>(e =>
            {
                if (!_dragging) return;
                _orbit += new Vector2(e.deltaPosition.x, e.deltaPosition.y) * 0.5f;
                _orbit.y = Mathf.Clamp(_orbit.y, -89, 89);
                Render();
            });
            RegisterCallback<WheelEvent>(e =>
            {
                _zoom = Mathf.Clamp(_zoom * (1 + Mathf.Sign(e.delta.y) * 0.1f), 0.2f, 5);
                Render();
                e.StopPropagation();
            });
        }

        /// <summary>Shows a mesh (not owned: the caller keeps it alive).</summary>
        public void Show(Mesh mesh)
        {
            _mesh = mesh;
            RebuildWire();
            Render();
        }

        void RebuildWire()
        {
            if (_wireMesh == null) _wireMesh = new Mesh { hideFlags = HideFlags.HideAndDontSave, indexFormat = IndexFormat.UInt32 };
            _wireMesh.Clear();
            if (_mesh == null || _mesh.vertexCount == 0) return;
            _wireMesh.vertices = _mesh.vertices;
            var lines = new List<int>();
            for (int s = 0; s < _mesh.subMeshCount; s++)
            {
                if (_mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                var t = _mesh.GetTriangles(s);
                for (int i = 0; i + 2 < t.Length; i += 3)
                {
                    lines.Add(t[i]); lines.Add(t[i + 1]);
                    lines.Add(t[i + 1]); lines.Add(t[i + 2]);
                    lines.Add(t[i + 2]); lines.Add(t[i]);
                }
            }
            _wireMesh.SetIndices(lines, MeshTopology.Lines, 0);
        }

        static Material NewMaterial(string shader, Color color)
        {
            var found = Shader.Find(shader);
            if (found == null) found = Shader.Find("Hidden/InternalErrorShader");
            var m = new Material(found) { hideFlags = HideFlags.HideAndDontSave };
            if (m.HasProperty("_BaseColor")) m.SetColor("_BaseColor", color);
            if (m.HasProperty("_Color")) m.SetColor("_Color", color);
            return m;
        }

        internal static Texture2D CheckerTexture(int size = 512, int cells = 8)
        {
            var texture = new Texture2D(size, size, TextureFormat.RGBA32, true) { hideFlags = HideFlags.HideAndDontSave };
            var pixels = new Color32[size * size];
            for (int y = 0; y < size; y++)
                for (int x = 0; x < size; x++)
                {
                    int cx = x * cells / size, cy = y * cells / size;
                    var hue = Color.HSVToRGB((cx + cy * cells) % 12 / 12f, 0.45f, (cx + cy) % 2 == 0 ? 0.95f : 0.55f);
                    bool line = x % (size / cells) < 2 || y % (size / cells) < 2;
                    pixels[y * size + x] = line ? new Color32(30, 30, 30, 255) : (Color32)hue;
                }
            texture.SetPixels32(pixels);
            texture.Apply();
            return texture;
        }

        void EnsurePreview()
        {
            if (_preview != null) return;
            _preview = new PreviewRenderUtility();
            _preview.camera.fieldOfView = 28;
            _preview.camera.clearFlags = CameraClearFlags.SolidColor;
            _preview.camera.backgroundColor = new Color(0.16f, 0.17f, 0.19f);
            _preview.lights[0].intensity = 1.2f;
            _preview.lights[0].transform.rotation = Quaternion.Euler(40, 40, 0);
            _preview.lights[1].intensity = 0.6f;
            _preview.ambientColor = new Color(0.25f, 0.27f, 0.3f);
            _surface = NewMaterial("Universal Render Pipeline/Lit", new Color(0.72f, 0.73f, 0.76f));
            _checkerTexture = CheckerTexture();
            _checker = NewMaterial("Universal Render Pipeline/Lit", Color.white);
            if (_checker.HasProperty("_BaseMap")) _checker.SetTexture("_BaseMap", _checkerTexture);
            _checker.mainTexture = _checkerTexture;
            _wire = NewMaterial("Universal Render Pipeline/Unlit", new Color(0.08f, 0.09f, 0.1f));
        }

        public void Render()
        {
            var size = contentRect.size;
            bool has = _mesh != null && _mesh.vertexCount > 0;
            _empty.style.display = has ? DisplayStyle.None : DisplayStyle.Flex;
            _image.style.display = has ? DisplayStyle.Flex : DisplayStyle.None;
            if (!has) return;
            // Before the first layout, render at the usual size.
            int w = size.x > 8 ? (int)size.x : 640, h = size.y > 8 ? (int)size.y : 360;
            EnsurePreview();

            Bounds b = _mesh.bounds;
            float radius = Mathf.Max(b.extents.magnitude, 1e-4f);
            float distance = radius * 4.4f * _zoom;
            var rotation = Quaternion.Euler(-_orbit.y, _orbit.x, 0);
            _preview.camera.transform.SetPositionAndRotation(b.center - rotation * Vector3.forward * distance, rotation);
            _preview.camera.nearClipPlane = Mathf.Max(0.001f, distance - radius * 2);
            _preview.camera.farClipPlane = distance + radius * 2;

            _preview.BeginStaticPreview(new Rect(0, 0, w, h));
            var material = _showChecker ? _checker : _surface;
            var mesh = _mesh;
            Mesh checkerCopy = null;
            if (_showChecker && _uvChannel != 0)
            {
                // The checker shows the chosen channel: move it into channel 0 of a copy.
                var uvs = new List<Vector2>();
                _mesh.GetUVs(_uvChannel, uvs);
                if (uvs.Count == _mesh.vertexCount)
                {
                    checkerCopy = UnityEngine.Object.Instantiate(_mesh);
                    checkerCopy.SetUVs(0, uvs);
                    mesh = checkerCopy;
                }
            }
            for (int s = 0; s < mesh.subMeshCount; s++) _preview.DrawMesh(mesh, Matrix4x4.identity, material, s);
            if (_wireframe && _wireMesh.vertexCount > 0)
            {
                // Pulled a hair towards the camera so the lines sit on top of the surface.
                var towards = Matrix4x4.Translate(rotation * Vector3.back * radius * 0.002f);
                _preview.DrawMesh(_wireMesh, towards, _wire, 0);
            }
            _preview.Render(true);
            var texture = _preview.EndStaticPreview();
            if (_rendered != null) UnityEngine.Object.DestroyImmediate(_rendered);
            _rendered = texture;
            _image.image = texture;
            if (checkerCopy != null) UnityEngine.Object.DestroyImmediate(checkerCopy);
        }

        public void Dispose()
        {
            _preview?.Cleanup();
            _preview = null;
            foreach (var o in new UnityEngine.Object[] { _surface, _checker, _wire, _checkerTexture, _rendered, _wireMesh })
                if (o != null) UnityEngine.Object.DestroyImmediate(o);
            _wireMesh = null;
            _rendered = null;
        }
    }

    /// <summary>The islands of one UV channel, drawn in the unit square.</summary>
    internal sealed class UvLayoutView : VisualElement
    {
        const int MaxTriangles = 20000;
        Vector2[] _uvs;
        int[] _triangles;

        public UvLayoutView()
        {
            AddToClassList("ages-geom-uv");
            generateVisualContent += Draw;
        }

        public string Show(Mesh mesh, int channel)
        {
            _uvs = null;
            _triangles = null;
            string text = "No UVs in this channel.";
            if (mesh != null)
            {
                var uvs = new List<Vector2>();
                mesh.GetUVs(channel, uvs);
                if (uvs.Count == mesh.vertexCount && uvs.Count > 0)
                {
                    _uvs = uvs.ToArray();
                    _triangles = mesh.triangles;
                    int count = _triangles.Length / 3;
                    text = count > MaxTriangles ? $"UV{channel}: first {MaxTriangles} of {count} triangles" : $"UV{channel}: {count} triangles";
                }
            }
            MarkDirtyRepaint();
            return text;
        }

        void Draw(MeshGenerationContext context)
        {
            var r = contentRect;
            float side = Mathf.Min(r.width, r.height);
            if (side <= 4) return;
            var p = context.painter2D;
            Vector2 At(Vector2 uv) => new Vector2(uv.x * side, (1 - uv.y) * side);

            p.strokeColor = new Color(0.5f, 0.5f, 0.5f, 0.8f);
            p.lineWidth = 1;
            p.BeginPath();
            p.MoveTo(At(new Vector2(0, 0)));
            p.LineTo(At(new Vector2(1, 0)));
            p.LineTo(At(new Vector2(1, 1)));
            p.LineTo(At(new Vector2(0, 1)));
            p.ClosePath();
            p.Stroke();
            if (_uvs == null) return;

            p.strokeColor = new Color(0.35f, 0.75f, 0.95f, 0.9f);
            p.lineWidth = 0.6f;
            int n = Mathf.Min(_triangles.Length / 3, MaxTriangles);
            for (int start = 0; start < n; start += 500) // one path per batch keeps each draw small
            {
                p.BeginPath();
                for (int t = start; t < Mathf.Min(n, start + 500); t++)
                {
                    p.MoveTo(At(_uvs[_triangles[t * 3]]));
                    p.LineTo(At(_uvs[_triangles[t * 3 + 1]]));
                    p.LineTo(At(_uvs[_triangles[t * 3 + 2]]));
                    p.ClosePath();
                }
                p.Stroke();
            }
        }
    }
}
