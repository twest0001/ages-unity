// Procedural meshes for the test scene.
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;
using VirtualGeometry;

public static class VGDenseMeshes
{
    /// <summary>One LOD level of a DAG as an ordinary mesh (level 0 = the full-detail source).</summary>
    public static Mesh FromDagLevel(VGMeshAsset asset, int level)
    {
        var positions = new List<Vector3>();
        var normals = new List<Vector3>();
        var uvs = new List<Vector2>();
        var indices = new List<int>();
        foreach (var c in asset.clusters)
        {
            if (c.LodLevel != level) continue;
            int first = positions.Count;
            for (int i = 0; i < c.VertexCount; i++)
            {
                var v = asset.vertices[c.vertexOffset + i];
                positions.Add(v.position);
                normals.Add(VGPacking.DecodeOctNormal(v.normalOct));
                uvs.Add(v.uv);
            }
            for (int t = 0; t < c.TriangleCount; t++)
            {
                VGPacking.UnpackTriangle(asset.triangles[c.triangleOffset + t], out int a, out int b, out int d);
                indices.Add(first + a); indices.Add(first + b); indices.Add(first + d);
            }
        }
        var mesh = new Mesh { name = $"{asset.name}_lod{level}", indexFormat = IndexFormat.UInt32 };
        mesh.SetVertices(positions);
        mesh.SetNormals(normals);
        mesh.SetUVs(0, uvs);
        mesh.SetTriangles(indices, 0);
        mesh.RecalculateBounds();
        return mesh;
    }

    /// <summary>Dense bumpy sphere (input for the DAG builder). segments=256 gives about 260k triangles.</summary>
    public static Mesh Rock(int segments, float radius, int seed)
    {
        int rings = segments / 2;
        var positions = new List<Vector3>();
        var uvs = new List<Vector2>();
        var indices = new List<int>();
        for (int y = 0; y <= rings; y++)
        for (int x = 0; x <= segments; x++)
        {
            float u = x / (float)segments, v = y / (float)rings;
            float theta = v * Mathf.PI, phi = u * 2f * Mathf.PI;
            var n = new Vector3(Mathf.Sin(theta) * Mathf.Cos(phi), Mathf.Cos(theta), Mathf.Sin(theta) * Mathf.Sin(phi));
            float bump = 1f + 0.18f * Mathf.Sin(n.x * 5f + seed) * Mathf.Sin(n.y * 7f) * Mathf.Sin(n.z * 6f)
                            + 0.03f * Mathf.Sin(n.x * 31f) * Mathf.Sin(n.y * 29f + seed) * Mathf.Sin(n.z * 37f);
            positions.Add(n * (radius * bump));
            uvs.Add(new Vector2(u, v));
        }
        int row = segments + 1;
        for (int y = 0; y < rings; y++)
        for (int x = 0; x < segments; x++)
        {
            int a = y * row + x, b = a + 1, c = a + row, d = c + 1;
            indices.Add(a); indices.Add(b); indices.Add(c);
            indices.Add(b); indices.Add(d); indices.Add(c);
        }
        var mesh = new Mesh { name = $"VGRock{seed}", indexFormat = IndexFormat.UInt32 };
        mesh.SetVertices(positions);
        mesh.SetUVs(0, uvs);
        mesh.SetTriangles(indices, 0);
        mesh.RecalculateNormals();
        mesh.RecalculateBounds();
        return mesh;
    }
}
