// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Diagnostics;
using UnityEngine;

namespace Ages.Geometry.Samples
{
    /// <summary>Union, difference and intersection of a moving capsule and a box, recomputed every frame.</summary>
    public sealed class BooleanDemo : GeometryDemo
    {
        static readonly BooleanKind[] Kinds = { BooleanKind.Union, BooleanKind.Difference, BooleanKind.Intersect };
        static readonly string[] Names = { "Union", "Difference", "Intersection" };

        sealed class Station
        {
            public AgesMesh Result;
            public GeometryRequest Request;
            public Mesh Mesh, Wire;
            public Transform Root;
            public TextMesh Label;
            public double Milliseconds;
        }

        readonly Station[] _stations = new Station[3];
        readonly Stopwatch _watch = new Stopwatch();
        AgesMesh _box, _tool;

        public int Failures { get; private set; }
        public int Evaluations { get; private set; }

        /// <summary>Where the moving shape is at a time, in each station's space.</summary>
        public static Matrix4x4 ToolPlacement(float t) =>
            Matrix4x4.TRS(new Vector3(0.55f * Mathf.Sin(t * 0.9f), 0.45f * Mathf.Sin(t * 0.63f + 1.2f), 0.35f * Mathf.Cos(t * 0.8f)),
                          Quaternion.Euler(31 * t, 47 * t, 19 * t), Vector3.one);

        protected override void Build()
        {
            _box = AgesMesh.Primitive(PrimitiveKind.Box, new Vector3(1.3f, 1.3f, 1.3f), new Vector3Int(3, 3, 3));
            _tool = AgesMesh.Primitive(PrimitiveKind.Capsule, new Vector3(0.38f, 1.25f, 0), new Vector3Int(10, 40, 12), materialId: 1);
            for (int i = 0; i < 3; i++)
            {
                var s = _stations[i] = new Station { Result = new AgesMesh(), Mesh = Own(new Mesh()), Wire = Own(new Mesh()) };
                s.Mesh.MarkDynamic();
                var position = new Vector3((i - 1) * 2.6f, 0, 0);
                var renderer = Show(Names[i], s.Mesh, position, materials[0], capMaterial);
                s.Root = renderer.transform;
                var wire = Show("Wire", s.Wire, position, wireMaterial);
                wire.transform.SetParent(s.Root, false);
                wire.transform.localPosition = Vector3.zero;
                s.Request = AgesGeometry.Boolean(s.Result, _tool, s.Result, GeometryDefaults.Boolean(Kinds[i]), null, Matrix4x4.identity);
                s.Label = Label(Names[i], position + new Vector3(0, -1.45f, 0));
            }
        }

        protected override void Tick(float dt)
        {
            var placement = ToolPlacement(Elapsed);
            foreach (var s in _stations)
            {
                _watch.Restart();
                s.Result.CopyFrom(_box);
                AgesGeometry.SetBooleanPlacement(s.Request, null, placement);
                var report = s.Request.Execute();
                _watch.Stop();
                Evaluations++;
                if (!report.Succeeded)
                {
                    Failures++;
                    report.Log(this);
                    continue;
                }
                s.Milliseconds = s.Milliseconds <= 0 ? _watch.Elapsed.TotalMilliseconds
                    : Mathf.Lerp((float)s.Milliseconds, (float)_watch.Elapsed.TotalMilliseconds, 0.08f);
                s.Result.ToMesh(s.Mesh);
                Wireframe(s.Mesh, s.Wire);
                // Turn the stations a little so the cut faces are seen from more than one side.
                s.Root.localRotation = Quaternion.Euler(0, 25 + 20 * Mathf.Sin(Elapsed * 0.35f), 0);
            }
            for (int i = 0; i < 3; i++) _stations[i].Label.text = $"{Names[i]}\n{_stations[i].Milliseconds:0.0} ms";
        }

        protected override void OnDestroy()
        {
            foreach (var s in _stations)
            {
                s?.Request?.Dispose();
                s?.Result?.Dispose();
            }
            _box?.Dispose();
            _tool?.Dispose();
            base.OnDestroy();
        }
    }
}
