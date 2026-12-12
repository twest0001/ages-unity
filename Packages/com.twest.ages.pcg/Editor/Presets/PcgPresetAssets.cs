// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Pcg.Editor
{
    /// <summary>
    /// The meshes, materials and ground the procedural presets use: built here from primitives
    /// so a preset works in an empty scene with no other assets. Saved once under the AGES
    /// generated-files folder (Procedural/Presets) and reused afterwards.
    /// </summary>
    internal static class PcgPresetAssets
    {
        public static string Folder => AgesPaths.Ensure(AgesPaths.Shared("Procedural") + "/Presets");

        static T Load<T>(string file) where T : Object => AssetDatabase.LoadAssetAtPath<T>($"{Folder}/{file}");

        static T Keep<T>(string file, T asset) where T : Object
        {
            string path = $"{Folder}/{file}";
            AssetDatabase.CreateAsset(asset, path);
            return AssetDatabase.LoadAssetAtPath<T>(path);
        }

        // ---- materials -------------------------------------------------------------------------------------------

        public static Material Material(string name, Color color, float smoothness = 0.15f)
        {
            var existing = Load<Material>(name + ".mat");
            if (existing != null) return existing;
            var pipeline = GraphicsSettings.currentRenderPipeline;
            var shader = pipeline != null && pipeline.defaultShader != null ? pipeline.defaultShader : Shader.Find("Standard");
            var material = new Material(shader) { name = name, color = color, enableInstancing = true };
            if (material.HasProperty("_BaseColor")) material.SetColor("_BaseColor", color);
            if (material.HasProperty("_Smoothness")) material.SetFloat("_Smoothness", smoothness);
            return Keep(name + ".mat", material);
        }

        public static Material Bark => Material("PresetBark", new Color(0.33f, 0.22f, 0.13f));
        public static Material Leaves => Material("PresetLeaves", new Color(0.13f, 0.34f, 0.15f));
        public static Material Stone => Material("PresetStone", new Color(0.46f, 0.45f, 0.43f), 0.2f);
        public static Material Wood => Material("PresetWood", new Color(0.52f, 0.37f, 0.22f));
        public static Material Plaster => Material("PresetPlaster", new Color(0.86f, 0.80f, 0.68f));
        public static Material Roof => Material("PresetRoof", new Color(0.55f, 0.2f, 0.16f));
        public static Material Gravel => Material("PresetGravel", new Color(0.62f, 0.57f, 0.47f));

        // ---- meshes ----------------------------------------------------------------------------------------------

        sealed class Builder
        {
            public readonly List<Vector3> V = new List<Vector3>(), N = new List<Vector3>();
            public readonly List<Vector2> UV = new List<Vector2>();
            public readonly List<List<int>> T = new List<List<int>>();

            List<int> Sub(int s)
            {
                while (T.Count <= s) T.Add(new List<int>());
                return T[s];
            }

            /// <summary>A surface of revolution; each profile segment has its own rings, so edges stay hard.</summary>
            public void Lathe(int sub, int sides, Vector3 origin, params (float r, float y)[] profile)
            {
                var tri = Sub(sub);
                for (int i = 0; i + 1 < profile.Length; i++)
                {
                    var (r0, y0) = profile[i];
                    var (r1, y1) = profile[i + 1];
                    float dr = r1 - r0, dy = y1 - y0;
                    bool cap = Mathf.Abs(dr) > 1e-4f && Mathf.Abs(dy) < 1e-4f; // a disc: its normal is up or down
                    int start = V.Count;
                    for (int s = 0; s <= sides; s++)
                    {
                        float a = s / (float)sides * Mathf.PI * 2, c = Mathf.Cos(a), sn = Mathf.Sin(a);
                        Vector3 n = cap ? new Vector3(0, dr > 0 ? -1 : 1, 0) : new Vector3(c * dy, -dr, sn * dy).normalized;
                        V.Add(origin + new Vector3(c * r0, y0, sn * r0));
                        V.Add(origin + new Vector3(c * r1, y1, sn * r1));
                        N.Add(n);
                        N.Add(n);
                        UV.Add(new Vector2(s / (float)sides, 0));
                        UV.Add(new Vector2(s / (float)sides, 1));
                    }
                    for (int s = 0; s < sides; s++)
                    {
                        int a = start + s * 2;
                        tri.Add(a); tri.Add(a + 1); tri.Add(a + 2); tri.Add(a + 2); tri.Add(a + 1); tri.Add(a + 3);
                    }
                }
            }

            public void Box(int sub, Vector3 center, Vector3 size)
            {
                var h = size * 0.5f;
                Quad(sub, center + new Vector3(h.x, 0, 0), Vector3.right, Vector3.up * h.y, Vector3.forward * h.z);
                Quad(sub, center - new Vector3(h.x, 0, 0), Vector3.left, Vector3.up * h.y, Vector3.back * h.z);
                Quad(sub, center + new Vector3(0, h.y, 0), Vector3.up, Vector3.forward * h.z, Vector3.right * h.x);
                Quad(sub, center - new Vector3(0, h.y, 0), Vector3.down, Vector3.right * h.x, Vector3.forward * h.z);
                Quad(sub, center + new Vector3(0, 0, h.z), Vector3.forward, Vector3.right * h.x, Vector3.up * h.y);
                Quad(sub, center - new Vector3(0, 0, h.z), Vector3.back, Vector3.up * h.y, Vector3.right * h.x);
            }

            void Quad(int sub, Vector3 c, Vector3 n, Vector3 u, Vector3 v)
            {
                int i = V.Count;
                V.Add(c - u - v); V.Add(c + u - v); V.Add(c + u + v); V.Add(c - u + v);
                for (int k = 0; k < 4; k++) N.Add(n);
                UV.Add(new Vector2(0, 0)); UV.Add(new Vector2(1, 0)); UV.Add(new Vector2(1, 1)); UV.Add(new Vector2(0, 1));
                var tri = Sub(sub);
                // Unity's front face has the normal cross(b - a, c - a).
                if (Vector3.Dot(Vector3.Cross(u, v), n) > 0) { tri.Add(i); tri.Add(i + 1); tri.Add(i + 2); tri.Add(i); tri.Add(i + 2); tri.Add(i + 3); }
                else { tri.Add(i); tri.Add(i + 2); tri.Add(i + 1); tri.Add(i); tri.Add(i + 3); tri.Add(i + 2); }
            }

            /// <summary>A gable roof: two sloped planes and two triangular ends, ridge along x.</summary>
            public void Gable(int roofSub, int wallSub, Vector3 baseCenter, float width, float depth, float rise, float overhang)
            {
                float hw = width * 0.5f + overhang, hd = depth * 0.5f + overhang;
                var ridgeA = baseCenter + new Vector3(-hw, rise, 0);
                var ridgeB = baseCenter + new Vector3(hw, rise, 0);
                Face(roofSub, baseCenter + new Vector3(-hw, 0, hd), baseCenter + new Vector3(hw, 0, hd), ridgeB, ridgeA);
                Face(roofSub, baseCenter + new Vector3(hw, 0, -hd), baseCenter + new Vector3(-hw, 0, -hd), ridgeA, ridgeB);
                Tri(wallSub, baseCenter + new Vector3(hw, 0, hd), baseCenter + new Vector3(hw, 0, -hd), ridgeB);
                Tri(wallSub, baseCenter + new Vector3(-hw, 0, -hd), baseCenter + new Vector3(-hw, 0, hd), ridgeA);
            }

            void Face(int sub, Vector3 a, Vector3 b, Vector3 c, Vector3 d)
            {
                var n = Vector3.Cross(b - a, d - a).normalized;
                int i = V.Count;
                V.Add(a); V.Add(b); V.Add(c); V.Add(d);
                for (int k = 0; k < 4; k++) N.Add(n);
                UV.Add(new Vector2(0, 0)); UV.Add(new Vector2(1, 0)); UV.Add(new Vector2(1, 1)); UV.Add(new Vector2(0, 1));
                var tri = Sub(sub);
                tri.Add(i); tri.Add(i + 1); tri.Add(i + 2); tri.Add(i); tri.Add(i + 2); tri.Add(i + 3);
            }

            void Tri(int sub, Vector3 a, Vector3 b, Vector3 c)
            {
                var n = Vector3.Cross(b - a, c - a).normalized;
                int i = V.Count;
                V.Add(a); V.Add(b); V.Add(c);
                for (int k = 0; k < 3; k++) N.Add(n);
                UV.Add(new Vector2(0, 0)); UV.Add(new Vector2(1, 0)); UV.Add(new Vector2(0.5f, 1));
                var tri = Sub(sub);
                tri.Add(i); tri.Add(i + 1); tri.Add(i + 2);
            }

            public Mesh ToMesh(string name)
            {
                var mesh = new Mesh { name = name, indexFormat = V.Count > 65000 ? IndexFormat.UInt32 : IndexFormat.UInt16 };
                mesh.SetVertices(V);
                mesh.SetNormals(N);
                mesh.SetUVs(0, UV);
                mesh.subMeshCount = Mathf.Max(1, T.Count);
                for (int s = 0; s < T.Count; s++) mesh.SetTriangles(T[s], s);
                mesh.RecalculateBounds();
                return mesh;
            }
        }

        static Mesh Cached(string name, Func<Mesh> build)
        {
            var mesh = Load<Mesh>(name + ".asset");
            if (mesh != null) return mesh;
            mesh = build();
            mesh.name = name;
            return Keep(name + ".asset", mesh);
        }

        /// <summary>A pine: trunk (submesh 0) and three stacked cones (submesh 1). About 6 m tall.</summary>
        public static Mesh Pine => Cached("PresetPine", () =>
        {
            var b = new Builder();
            b.Lathe(0, 8, Vector3.zero, (0.22f, 0f), (0.15f, 1.6f));
            b.Lathe(1, 12, Vector3.zero, (0f, 1.0f), (1.5f, 1.0f), (0f, 3.4f));
            b.Lathe(1, 12, Vector3.zero, (0f, 2.4f), (1.15f, 2.4f), (0f, 4.7f));
            b.Lathe(1, 12, Vector3.zero, (0f, 3.5f), (0.8f, 3.5f), (0f, 6.0f));
            return b.ToMesh("PresetPine");
        });

        /// <summary>A round deciduous tree: trunk and a squashed, lumpy crown. About 5 m tall.</summary>
        public static Mesh Oak => Cached("PresetOak", () =>
        {
            var b = new Builder();
            b.Lathe(0, 8, Vector3.zero, (0.28f, 0f), (0.18f, 2.2f));
            b.Lathe(1, 14, new Vector3(0, 3.4f, 0),
                    (0.01f, -1.6f), (0.9f, -1.35f), (1.55f, -0.6f), (1.8f, 0.2f), (1.5f, 1.0f), (0.8f, 1.5f), (0.01f, 1.65f));
            return b.ToMesh("PresetOak");
        });

        static Mesh Rock(string name, int seed, float squash) => Cached(name, () =>
        {
            // An octahedron cut into smaller triangles, pushed onto a lumpy sphere: shared vertices, so the normals blend.
            var verts = new List<Vector3> { Vector3.right, Vector3.left, Vector3.up, Vector3.down, Vector3.forward, Vector3.back };
            var tris = new List<int[]>
            {
                new[] { 0, 2, 4 }, new[] { 4, 2, 1 }, new[] { 1, 2, 5 }, new[] { 5, 2, 0 },
                new[] { 4, 3, 0 }, new[] { 1, 3, 4 }, new[] { 5, 3, 1 }, new[] { 0, 3, 5 },
            };
            for (int level = 0; level < 3; level++)
            {
                var cache = new Dictionary<long, int>();
                int Mid(int a, int c)
                {
                    long key = a < c ? (long)a << 32 | (uint)c : (long)c << 32 | (uint)a;
                    if (cache.TryGetValue(key, out int m)) return m;
                    verts.Add(((verts[a] + verts[c]) * 0.5f).normalized);
                    return cache[key] = verts.Count - 1;
                }
                var next = new List<int[]>();
                foreach (var t in tris)
                {
                    int ab = Mid(t[0], t[1]), bc = Mid(t[1], t[2]), ca = Mid(t[2], t[0]);
                    next.Add(new[] { t[0], ab, ca }); next.Add(new[] { t[1], bc, ab });
                    next.Add(new[] { t[2], ca, bc }); next.Add(new[] { ab, bc, ca });
                }
                tris = next;
            }
            var random = new System.Random(seed);
            var offset = new Vector3((float)random.NextDouble(), (float)random.NextDouble(), (float)random.NextDouble()) * 40;
            var positions = new Vector3[verts.Count];
            for (int i = 0; i < positions.Length; i++)
            {
                var d = verts[i];
                float lump = Mathf.PerlinNoise(offset.x + d.x * 1.6f + d.z, offset.y + d.y * 1.6f + d.x) * 0.55f +
                             Mathf.PerlinNoise(offset.z + d.z * 3.1f, offset.x + d.y * 3.1f) * 0.25f;
                var p = d * (0.42f + lump * 0.35f);
                p.y *= squash;
                positions[i] = p;
            }
            var mesh = new Mesh { indexFormat = IndexFormat.UInt16 };
            mesh.vertices = positions;
            var uv = new Vector2[positions.Length];
            for (int i = 0; i < uv.Length; i++) uv[i] = new Vector2(positions[i].x + 0.5f, positions[i].z + 0.5f);
            mesh.uv = uv;
            var indices = new List<int>();
            foreach (var t in tris) indices.AddRange(t);
            mesh.triangles = indices.ToArray();
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            // Sit on the ground.
            var shifted = mesh.vertices;
            float low = mesh.bounds.min.y;
            for (int i = 0; i < shifted.Length; i++) shifted[i].y -= low;
            mesh.vertices = shifted;
            mesh.RecalculateBounds();
            return mesh;
        });

        public static Mesh RockA => Rock("PresetRockA", 11, 0.7f);
        public static Mesh RockB => Rock("PresetRockB", 29, 0.55f);
        public static Mesh RockC => Rock("PresetRockC", 47, 0.85f);

        /// <summary>A fence post, 1.2 m tall.</summary>
        public static Mesh Post => Cached("PresetPost", () =>
        {
            var b = new Builder();
            b.Box(0, new Vector3(0, 0.6f, 0), new Vector3(0.14f, 1.2f, 0.14f));
            return b.ToMesh("PresetPost");
        });

        /// <summary>A bead of a rail: a short round bar; beads at 10 cm spacing read as one rail.</summary>
        public static Mesh RailBead => Cached("PresetRailBead", () =>
        {
            var b = new Builder();
            b.Lathe(0, 8, Vector3.zero, (0.0f, -0.055f), (0.05f, -0.055f), (0.05f, 0.055f), (0.0f, 0.055f));
            return b.ToMesh("PresetRailBead");
        });

        /// <summary>A flat stepping stone about 0.8 m across.</summary>
        public static Mesh Slab => Cached("PresetSlab", () =>
        {
            var b = new Builder();
            b.Lathe(0, 10, Vector3.zero, (0.4f, 0.0f), (0.34f, 0.07f), (0.0f, 0.07f));
            return b.ToMesh("PresetSlab");
        });

        static Mesh House(string name, float w, float d, float h, float rise) => Cached(name, () =>
        {
            var b = new Builder();
            b.Box(0, new Vector3(0, h * 0.5f, 0), new Vector3(w, h, d));
            b.Box(0, new Vector3(w * 0.15f, 0.9f, d * 0.5f + 0.02f), new Vector3(0.9f, 1.8f, 0.06f)); // door slab, same wall material
            b.Gable(1, 0, new Vector3(0, h, 0), w, d, rise, 0.35f);
            return b.ToMesh(name);
        });

        public static Mesh HouseSmall => House("PresetHouseSmall", 6f, 5f, 3.2f, 2f);
        public static Mesh HouseLong => House("PresetHouseLong", 9f, 5.5f, 3.4f, 2.4f);

        // ---- ground ----------------------------------------------------------------------------------------------

        static TerrainLayer GrassLayer()
        {
            var layer = Load<TerrainLayer>("PresetGrass.terrainlayer");
            if (layer != null) return layer;
            var texture = new Texture2D(32, 32, TextureFormat.RGB24, true) { name = "PresetGrassColour", wrapMode = TextureWrapMode.Repeat };
            var random = new Unity.Mathematics.Random(0x9E3779B9u);
            var pixels = new Color[32 * 32];
            for (int i = 0; i < pixels.Length; i++) pixels[i] = new Color(0.30f, 0.42f, 0.17f) * (0.9f + 0.2f * random.NextFloat());
            texture.SetPixels(pixels);
            texture.Apply();
            texture = Keep("PresetGrassColour.asset", texture);
            return Keep("PresetGrass.terrainlayer", new TerrainLayer { name = "PresetGrass", diffuseTexture = texture, tileSize = new Vector2(8, 8) });
        }

        /// <summary>A terrain of <paramref name="width"/> metres centred on the origin, with gentle hills (hills 0 = flat).</summary>
        public static Terrain Ground(string name, float width, float hills)
        {
            const int resolution = 129;
            var data = new TerrainData { heightmapResolution = resolution, alphamapResolution = 64, baseMapResolution = 64 };
            data.size = new Vector3(width, 30, width);
            var heights = new float[resolution, resolution];
            for (int z = 0; z < resolution; z++)
                for (int x = 0; x < resolution; x++)
                {
                    float wx = x * width / (resolution - 1), wz = z * width / (resolution - 1);
                    float h = Mathf.PerlinNoise(7.3f + wx / 55f, 3.1f + wz / 55f) * 0.7f + Mathf.PerlinNoise(1.7f + wx / 17f, 9.9f + wz / 17f) * 0.3f;
                    heights[z, x] = (0.2f + h * hills / 30f * 2f);
                }
            data.SetHeights(0, 0, heights);
            // An asset first: only then do layers keep their alpha maps. Every preset instance gets its own.
            string path = AssetDatabase.GenerateUniqueAssetPath($"{Folder}/{name} Terrain.asset");
            AssetDatabase.CreateAsset(data, path);
            data.terrainLayers = new[] { GrassLayer() };
            EditorUtility.SetDirty(data);
            var go = Terrain.CreateTerrainGameObject(data);
            go.name = name;
            go.transform.position = new Vector3(-width / 2, -30 * 0.2f, -width / 2);
            var terrain = go.GetComponent<Terrain>();
            var pipeline = GraphicsSettings.currentRenderPipeline;
            if (pipeline != null && pipeline.defaultTerrainMaterial != null) terrain.materialTemplate = pipeline.defaultTerrainMaterial;
            return terrain;
        }
    }
}
