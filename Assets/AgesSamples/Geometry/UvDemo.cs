// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Geometry.Samples
{
    /// <summary>
    /// One rock unwrapped three ways, each with a checker and a normal map (which needs
    /// the recomputed tangents), and its UV layout below.
    /// </summary>
    public sealed class UvDemo : GeometryDemo
    {
        static readonly UnwrapMethod[] Methods = { UnwrapMethod.Atlas, UnwrapMethod.Patches, UnwrapMethod.Box };

        readonly List<Transform> _rocks = new List<Transform>();
        readonly List<Object> _owned = new List<Object>();

        public int Unwrapped { get; private set; }

        protected override void Build()
        {
            var checker = Checker();
            var bumps = Bumps();
            var rough = Own(Rock(40, 0.85f, 11));
            for (int i = 0; i < Methods.Length; i++)
            {
                var mesh = Own(new Mesh());
                using (var work = AgesMesh.FromMesh(rough))
                {
                    var recipe = new GeometryStep[]
                    {
                        new SimplifyStep { count = 3000 },
                        new UnwrapStep { method = Methods[i], uvChannel = 0 },
                        new TangentsStep(),
                    };
                    bool ok = true;
                    foreach (var step in recipe) ok &= step.Apply(work).Log(this).Succeeded;
                    if (ok) Unwrapped++;
                    work.ToMesh(mesh);
                }
                var material = new Material(materials[0]);
                _owned.Add(material);
                material.SetColor("_BaseColor", Color.white);
                material.SetTexture("_BaseMap", checker);
                material.SetTexture("_BumpMap", bumps);
                material.SetFloat("_BumpScale", 1);
                material.EnableKeyword("_NORMALMAP");
                var position = new Vector3((i - 1) * 2.5f, 0.55f, 0);
                _rocks.Add(Show(Methods[i].ToString(), mesh, position, material).transform);

                var layout = Own(new Mesh());
                Wireframe(mesh, layout, uvSpace: true);
                var flat = Show("UVs", layout, position + new Vector3(0, -2.15f, 0), overlayMaterial);
                flat.transform.localScale = Vector3.one * 1.5f;
                var camera = Camera.main;
                if (camera != null) flat.transform.rotation = camera.transform.rotation;
                Label(Methods[i] == UnwrapMethod.Box ? "Box projection" : Methods[i].ToString(), position + new Vector3(0, 1.3f, 0), 0.2f);
            }
        }

        Texture2D Checker()
        {
            const int size = 512, cells = 16;
            var texture = new Texture2D(size, size, TextureFormat.RGBA32, true) { wrapMode = TextureWrapMode.Repeat, anisoLevel = 8 };
            _owned.Add(texture);
            var pixels = new Color32[size * size];
            for (int y = 0; y < size; y++)
                for (int x = 0; x < size; x++)
                {
                    int cx = x * cells / size, cy = y * cells / size;
                    var tint = Color.HSVToRGB((cx * 0.13f + cy * 0.29f) % 1f, 0.35f, ((cx + cy) & 1) == 0 ? 0.95f : 0.45f);
                    pixels[y * size + x] = tint;
                }
            texture.SetPixels32(pixels);
            texture.Apply();
            return texture;
        }

        Texture2D Bumps()
        {
            const int size = 512, cells = 32;
            var texture = new Texture2D(size, size, TextureFormat.RGBA32, true, linear: true) { wrapMode = TextureWrapMode.Repeat };
            _owned.Add(texture);
            var pixels = new Color32[size * size];
            for (int y = 0; y < size; y++)
                for (int x = 0; x < size; x++)
                {
                    // A round stud in every cell.
                    float u = (x * cells / (float)size) % 1 * 2 - 1, v = (y * cells / (float)size) % 1 * 2 - 1;
                    float r = Mathf.Sqrt(u * u + v * v);
                    var n = r < 0.7f ? new Vector3(u, v, Mathf.Sqrt(Mathf.Max(0.05f, 0.7f * 0.7f - r * r))).normalized : Vector3.forward;
                    pixels[y * size + x] = new Color(n.x * 0.5f + 0.5f, n.y * 0.5f + 0.5f, n.z * 0.5f + 0.5f, 1);
                }
            texture.SetPixels32(pixels);
            texture.Apply();
            return texture;
        }

        protected override void Tick(float dt)
        {
            var turn = Quaternion.Euler(0, Elapsed * 22, 0);
            foreach (var rock in _rocks) rock.localRotation = turn;
        }

        protected override void OnDestroy()
        {
            foreach (var o in _owned)
                if (o != null) Destroy(o);
            base.OnDestroy();
        }
    }
}
