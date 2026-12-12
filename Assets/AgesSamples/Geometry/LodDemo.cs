// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Diagnostics;
using UnityEngine;

namespace Ages.Geometry.Samples
{
    /// <summary>A 200k-triangle rock next to its simplified levels, with their edges drawn.</summary>
    public sealed class LodDemo : GeometryDemo
    {
        public int steps = 130;

        readonly List<Transform> _rocks = new List<Transform>();

        public int[] Triangles { get; private set; }
        public double GenerateMilliseconds { get; private set; }

        protected override void Build()
        {
            var levels = new List<LodLevel> { new LodLevel(25, 0.4f), new LodLevel(5, 0.2f), new LodLevel(1, 0.08f), new LodLevel(0.25f, 0.02f) };
            var original = Own(Rock(steps, 0.8f, 3));
            Mesh[] meshes;
            using (var source = AgesMesh.FromMesh(original))
            {
                var watch = Stopwatch.StartNew();
                meshes = GeometryLods.Generate(source, levels, "Rock", out var reports);
                GenerateMilliseconds = watch.Elapsed.TotalMilliseconds;
                foreach (var report in reports) report.Log(this);
            }
            var all = new List<Mesh> { original };
            foreach (var mesh in meshes)
                if (mesh != null) all.Add(Own(mesh));
            Triangles = new int[all.Count];
            for (int i = 0; i < all.Count; i++)
            {
                Triangles[i] = (int)(all[i].GetIndexCount(0) / 3);
                var position = new Vector3((i - (all.Count - 1) * 0.5f) * 2.25f, 0, 0);
                var rock = Show("LOD" + i, all[i], position, materials[0]);
                _rocks.Add(rock.transform);
                if (i > 0) // the original's edges would paint it black
                {
                    var wire = Own(new Mesh());
                    Wireframe(all[i], wire);
                    var lines = Show("Wire", wire, position, wireMaterial);
                    lines.transform.SetParent(rock.transform, false);
                    lines.transform.localPosition = Vector3.zero;
                    lines.transform.localScale = Vector3.one * 1.002f;
                }
                Label((i == 0 ? "Original" : "LOD " + i) + $"\n{Triangles[i]:N0} triangles", position + new Vector3(0, -1.5f, 0));
            }
            Label($"{levels.Count} levels simplified in {GenerateMilliseconds / 1000:0.0} s", new Vector3(0, 1.75f, 0), 0.18f);
        }

        protected override void Tick(float dt)
        {
            var turn = Quaternion.Euler(0, Elapsed * 24, 0);
            foreach (var rock in _rocks) rock.localRotation = turn;
        }
    }
}
