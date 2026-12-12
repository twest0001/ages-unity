// Procedural meshes and textures for the material checks (VGBuilderValidation and Assets/VGSamples/Materials).
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace VirtualGeometry.EditorTools
{
    public static class VGMaterialTestMeshes
    {
        /// <summary>Atlas layout of a UV-island mesh: island i maps the inset rectangle of cell i in a cells x cells grid.</summary>
        public struct Atlas
        {
            public int cells;
            public const float Inset = 0.12f; // of a cell, on every side: the gap between islands

            public Vector2 Uv(int island, float s, float t)
            {
                int cx = island % cells, cy = island / cells;
                float k = 1f / cells;
                return new Vector2((cx + Inset + (1f - 2f * Inset) * s) * k, (cy + Inset + (1f - 2f * Inset) * t) * k);
            }

            /// <summary>Island whose cell holds uv (-1 outside the atlas).</summary>
            public int Island(Vector2 uv)
            {
                int cx = Mathf.FloorToInt(uv.x * cells), cy = Mathf.FloorToInt(uv.y * cells);
                return cx < 0 || cy < 0 || cx >= cells || cy >= cells ? -1 : cy * cells + cx;
            }
        }

        /// <summary>
        /// Stepped pyramid shell, faceted, every face its own UV island of a trim atlas (as exported architecture is):
        /// submesh 0 = stone (vertical risers), submesh 1 = moss (horizontal treads and the top). Faces are sub x sub quads
        /// with a gentle bulge, so the simplifier has error to spend inside them.
        /// </summary>
        public static Mesh TrimPyramid(int steps, int sub, out Atlas atlas)
        {
            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var stone = new List<int>();
            var moss = new List<int>();
            var faces = new List<(Vector3 o, Vector3 du, Vector3 dv, Vector3 n, bool moss)>();
            for (int s = 0; s < steps; s++)
            {
                float half = steps - s, y0 = s, y1 = s + 1;
                for (int side = 0; side < 4; side++)
                {
                    var outward = Quaternion.Euler(0f, 90f * side, 0f) * Vector3.forward;
                    var along = Quaternion.Euler(0f, 90f * side, 0f) * Vector3.left;
                    Vector3 corner = outward * half - along * half;
                    faces.Add((corner + Vector3.up * y0, along * (2f * half), Vector3.up, outward, false)); // riser
                    // tread: the ring between this step and the next, as four (2 half - 1) x 1 strips in a pinwheel (no overlap)
                    if (half > 1f) faces.Add((corner + Vector3.up * y1, along * (2f * half - 1f), -outward, Vector3.up, true));
                }
            }
            faces.Add((new Vector3(1f, steps, -1f), new Vector3(-2f, 0f, 0f), new Vector3(0f, 0f, 2f), Vector3.up, true)); // top
            atlas = new Atlas { cells = Mathf.CeilToInt(Mathf.Sqrt(faces.Count)) };
            for (int f = 0; f < faces.Count; f++)
            {
                var (o, du, dv, n, isMoss) = faces[f];
                int b = positions.Count;
                for (int j = 0; j <= sub; j++)
                for (int i = 0; i <= sub; i++)
                {
                    float s = (float)i / sub, t = (float)j / sub;
                    float h = 0.06f * Mathf.Sin(Mathf.PI * s) * Mathf.Sin(Mathf.PI * t);
                    positions.Add(o + du * s + dv * t + n * h);
                    normals.Add(n);
                    uvs.Add(atlas.Uv(f, s, t));
                }
                var list = isMoss ? moss : stone;
                for (int j = 0; j < sub; j++)
                for (int i = 0; i < sub; i++)
                {
                    int a = b + j * (sub + 1) + i, c = a + 1, d = a + sub + 1, e = d + 1;
                    // Unity's front face: cross(b - a, c - a) points along the normal. (a, e, d) gives cross(du, dv).
                    if (Vector3.Dot(Vector3.Cross(du, dv), n) > 0f) list.AddRange(new[] { a, e, d, a, c, e });
                    else list.AddRange(new[] { a, d, e, a, e, c });
                }
            }
            var mesh = new Mesh { name = "VGTrimPyramid", indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions);
            mesh.SetNormals(normals);
            mesh.SetUVs(0, uvs);
            mesh.subMeshCount = 2;
            mesh.SetTriangles(stone, 0);
            mesh.SetTriangles(moss, 1);
            mesh.RecalculateTangents();
            return mesh;
        }

        /// <summary>Curved grid with per-face UVs: every quad its own island, smooth normals (every vertex a UV seam).
        /// twoMaterials: quads with i &lt; n / 2 in submesh 0, the rest in submesh 1.</summary>
        public static Mesh PerFaceUvGrid(int n, out Atlas atlas, bool twoMaterials = false)
        {
            atlas = new Atlas { cells = n };
            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var tris = new List<int>();
            var tris1 = new List<int>();
            for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
            {
                int b = positions.Count;
                int[,] c = { { i, j }, { i + 1, j }, { i + 1, j + 1 }, { i, j + 1 } };
                for (int k = 0; k < 4; k++)
                {
                    float x = 10f * c[k, 0] / n - 5f, z = 10f * c[k, 1] / n - 5f;
                    positions.Add(new Vector3(x, 0.6f * Mathf.Sin(0.7f * x) * Mathf.Cos(0.5f * z), z));
                    float dx = 0.42f * Mathf.Cos(0.7f * x) * Mathf.Cos(0.5f * z), dz = -0.3f * Mathf.Sin(0.7f * x) * Mathf.Sin(0.5f * z);
                    normals.Add(new Vector3(-dx, 1f, -dz).normalized);
                    uvs.Add(atlas.Uv(j * n + i, c[k, 0] - i, c[k, 1] - j));
                }
                (twoMaterials && i >= n / 2 ? tris1 : tris).AddRange(new[] { b, b + 2, b + 1, b, b + 3, b + 2 });
            }
            var mesh = new Mesh { name = "VGPerFaceUvGrid", indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions);
            mesh.SetNormals(normals);
            mesh.SetUVs(0, uvs);
            mesh.subMeshCount = twoMaterials ? 2 : 1;
            mesh.SetTriangles(tris, 0);
            if (twoMaterials) mesh.SetTriangles(tris1, 1);
            return mesh;
        }

        /// <summary>Leaf cards (two quads crossed per card, UVs 0..1) scattered in a square of the given size: a masked foliage part.</summary>
        public static Mesh CrossedCards(int count, float size, float cardSize, int seed)
        {
            var rng = new System.Random(seed);
            float R() => (float)rng.NextDouble();
            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var tris = new List<int>();
            for (int c = 0; c < count; c++)
            {
                var centre = new Vector3((R() - 0.5f) * size, 0.2f + R() * 1.5f, (R() - 0.5f) * size);
                float s = cardSize * (0.7f + 0.6f * R()), angle = R() * Mathf.PI;
                for (int q = 0; q < 2; q++)
                {
                    float a = angle + q * Mathf.PI * 0.5f;
                    var axis = new Vector3(Mathf.Cos(a), 0f, Mathf.Sin(a));
                    var n = Vector3.Cross(Vector3.up, axis).normalized; // matches the winding below
                    int b = positions.Count;
                    Vector2[] corners = { new Vector2(0, 0), new Vector2(1, 0), new Vector2(1, 1), new Vector2(0, 1) };
                    foreach (var k in corners)
                    {
                        positions.Add(centre + axis * ((k.x - 0.5f) * s) + Vector3.up * ((k.y - 0.5f) * s));
                        normals.Add(n);
                        uvs.Add(k);
                    }
                    tris.AddRange(new[] { b, b + 2, b + 1, b, b + 3, b + 2 });
                }
            }
            var mesh = new Mesh { name = "VGCrossedCards", indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions);
            mesh.SetNormals(normals);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(tris, 0);
            mesh.RecalculateTangents();
            return mesh;
        }

        /// <summary>Flat wall in the XY plane facing -Z, n x n quads, UV 0..1 over it, with tangents.</summary>
        public static Mesh Wall(int n, float width, float height)
        {
            var positions = new List<Vector3>();
            var uvs = new List<Vector2>();
            var tris = new List<int>();
            for (int j = 0; j <= n; j++)
            for (int i = 0; i <= n; i++)
            {
                positions.Add(new Vector3(width * ((float)i / n - 0.5f), height * (float)j / n, 0f));
                uvs.Add(new Vector2((float)i / n, (float)j / n));
            }
            for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
            {
                int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
                tris.AddRange(new[] { a, c, d, a, d, b });
            }
            var mesh = new Mesh { name = "VGWall", indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(tris, 0);
            mesh.RecalculateNormals();
            mesh.RecalculateTangents();
            return mesh;
        }

        // ---------------------------------------------------------------- textures

        static Texture2D NewTexture(string name, int size, bool linear, Color32[] pixels)
        {
            var t = new Texture2D(size, size, TextureFormat.RGBA32, true, linear)
            {
                name = name, wrapMode = TextureWrapMode.Repeat, filterMode = FilterMode.Trilinear, anisoLevel = 1,
            };
            t.SetPixels32(pixels);
            t.Apply(true, false);
            return t;
        }

        /// <summary>Leaf atlas: soft-edged leaf shapes, alpha 1 inside, 0 outside, with coverage-preserving mips at cutoff.</summary>
        public static Texture2D LeafTexture(int size, float cutoff)
        {
            var px = new Color32[size * size];
            var leaves = new[] { (0.30f, 0.32f, 0.20f, 0.10f, 0.6f), (0.68f, 0.30f, 0.18f, 0.09f, -0.5f), (0.50f, 0.70f, 0.22f, 0.11f, 0.2f), (0.22f, 0.72f, 0.12f, 0.07f, -0.9f), (0.80f, 0.74f, 0.12f, 0.06f, 1.1f) };
            for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                float u = (x + 0.5f) / size, v = (y + 0.5f) / size, a = 0f;
                foreach (var (cx, cy, rx, ry, rot) in leaves)
                {
                    float dx = u - cx, dy = v - cy;
                    float ex = (dx * Mathf.Cos(rot) + dy * Mathf.Sin(rot)) / rx, ey = (-dx * Mathf.Sin(rot) + dy * Mathf.Cos(rot)) / ry;
                    a = Mathf.Max(a, Mathf.Clamp01((1f - (ex * ex + ey * ey)) * 6f));
                }
                float g = 0.55f + 0.25f * Mathf.Sin(u * 40f) * Mathf.Sin(v * 37f);
                px[y * size + x] = new Color32((byte)(40 * g), (byte)(200 * g), (byte)(50 * g), (byte)(a * 255f));
            }
            var t = NewTexture("VG leaves", size, false, px);
            t.wrapMode = TextureWrapMode.Clamp;
            VGAlphaCoverage.PreserveCoverage(t, cutoff);
            return t;
        }

        /// <summary>
        /// Trim atlas for the UV-island meshes: island cells of stone (grey bricks) or moss (green), the gaps between
        /// islands and every unused cell bright orange. A triangle stretched over two islands shows orange.
        /// </summary>
        public static Texture2D TrimAtlasTexture(Atlas atlas, int size, Func<int, bool> isMoss, int islandCount)
        {
            var px = new Color32[size * size];
            var orange = new Color32(255, 110, 0, 255);
            for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                var uv = new Vector2((x + 0.5f) / size, (y + 0.5f) / size);
                int island = atlas.Island(uv);
                float cx = uv.x * atlas.cells - Mathf.Floor(uv.x * atlas.cells), cy = uv.y * atlas.cells - Mathf.Floor(uv.y * atlas.cells);
                bool inside = island >= 0 && island < islandCount && cx > Atlas.Inset && cx < 1f - Atlas.Inset && cy > Atlas.Inset && cy < 1f - Atlas.Inset;
                if (!inside) { px[y * size + x] = orange; continue; }
                if (isMoss(island))
                {
                    float m = 0.75f + 0.25f * Mathf.Sin(cx * 31f + island) * Mathf.Sin(cy * 23f);
                    px[y * size + x] = new Color32((byte)(60 * m), (byte)(150 * m), (byte)(55 * m), 255);
                }
                else
                {
                    // bricks: 4 rows, mortar lines darker
                    float row = cy * 4f;
                    float col = cx * 2f + (Mathf.FloorToInt(row) % 2) * 0.5f;
                    bool mortar = row - Mathf.Floor(row) < 0.1f || col - Mathf.Floor(col) < 0.05f;
                    byte g = (byte)(mortar ? 70 : 150 + (island * 13) % 40);
                    px[y * size + x] = new Color32(g, g, (byte)(g * 0.95f), 255);
                }
            }
            var t = NewTexture("VG trim atlas", size, false, px);
            t.filterMode = FilterMode.Bilinear; // islands are small: keep mips from bleeding the gaps into faces
            return t;
        }

        /// <summary>Brick maps for the normal-map check: albedo (sRGB), tangent-space normals and a mask (linear: R metallic, G occlusion, A smoothness).</summary>
        public static (Texture2D albedo, Texture2D normal, Texture2D mask) BrickMaps(int size)
        {
            var h = new float[size * size];
            for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                float v = (y + 0.5f) / size * 8f, u = (x + 0.5f) / size * 4f + (Mathf.FloorToInt(v) % 2) * 0.5f;
                float fu = u - Mathf.Floor(u), fv = v - Mathf.Floor(v);
                float edge = Mathf.Min(Mathf.Min(fu, 1f - fu) * 2f, Mathf.Min(fv, 1f - fv)); // distance to the mortar, in brick heights
                h[y * size + x] = Mathf.SmoothStep(0f, 1f, Mathf.Clamp01((edge - 0.04f) / 0.12f)); // 0 in the mortar, 1 on the brick
            }
            var albedo = new Color32[size * size];
            var normal = new Color32[size * size];
            var mask = new Color32[size * size];
            const float depth = 6f; // height scale in texels
            for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                float H(int xx, int yy) => h[((yy + size) % size) * size + (xx + size) % size];
                float dx = (H(x + 1, y) - H(x - 1, y)) * 0.5f * depth, dy = (H(x, y + 1) - H(x, y - 1)) * 0.5f * depth;
                var n = new Vector3(-dx, -dy, 1f).normalized;
                normal[y * size + x] = new Color32((byte)Mathf.RoundToInt((n.x * 0.5f + 0.5f) * 255f), (byte)Mathf.RoundToInt((n.y * 0.5f + 0.5f) * 255f),
                    (byte)Mathf.RoundToInt((n.z * 0.5f + 0.5f) * 255f), 255);
                float b = h[y * size + x];
                albedo[y * size + x] = Color32.Lerp(new Color32(90, 88, 84, 255), new Color32(170, 80, 55, 255), b);
                mask[y * size + x] = new Color32(0, (byte)Mathf.RoundToInt(Mathf.Lerp(0.25f, 1f, b) * 255f), 0, (byte)Mathf.RoundToInt(Mathf.Lerp(0.15f, 0.6f, b) * 255f));
            }
            return (NewTexture("VG brick albedo", size, false, albedo), NewTexture("VG brick normal", size, true, normal), NewTexture("VG brick mask", size, true, mask));
        }

        /// <summary>A one-slice Texture2DArray with the texture's pixels and mips (and its sampler settings).</summary>
        public static Texture2DArray ToArray(Texture2D t, bool linear)
        {
            var a = new Texture2DArray(t.width, t.height, 1, TextureFormat.RGBA32, t.mipmapCount, linear)
            {
                name = t.name + " array", wrapMode = t.wrapMode, filterMode = t.filterMode, anisoLevel = t.anisoLevel,
            };
            for (int m = 0; m < t.mipmapCount; m++) a.SetPixels32(t.GetPixels32(m), 0, m);
            a.Apply(false, false);
            return a;
        }
    }
}
