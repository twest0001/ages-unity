// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Diagnostics;
using UnityEngine;

namespace Ages.Geometry.Samples
{
    /// <summary>
    /// Overlapping primitives, the closed surface a voxel wrap makes of them, and that
    /// surface grown and shrunk as time passes.
    /// </summary>
    public sealed class VoxelDemo : GeometryDemo
    {
        const double Cell = 0.035;

        readonly Stopwatch _watch = new Stopwatch();
        AgesMesh _parts, _wrapped, _offset;
        Mesh _offsetMesh;
        Transform[] _roots;
        TextMesh _label;

        public int Failures { get; private set; }

        protected override void Build()
        {
            _parts = new AgesMesh().SetPrimitive(PrimitiveKind.Box, new Vector3(1.1f, 0.35f, 0.8f), new Vector3Int(1, 1, 1));
            Add(PrimitiveKind.BoxSphere, new Vector3(0.45f, 0, 0), new Vector3Int(14, 14, 14), new Vector3(0.45f, 0.3f, 0.1f), Quaternion.identity);
            Add(PrimitiveKind.Cylinder, new Vector3(0.2f, 1.4f, 0), default, new Vector3(-0.35f, 0.15f, 0), Quaternion.Euler(0, 0, 28));
            Add(PrimitiveKind.Capsule, new Vector3(0.16f, 1.3f, 0), default, new Vector3(0, 0.12f, -0.1f), Quaternion.Euler(90, 35, 0));
            Add(PrimitiveKind.Box, new Vector3(0.35f, 0.9f, 0.35f), new Vector3Int(1, 1, 1), new Vector3(0.1f, -0.25f, 0.2f), Quaternion.Euler(20, 45, 10));

            _wrapped = new AgesMesh();
            _offset = new AgesMesh();
            using (var wrap = AgesGeometry.Solidify(_parts, GeometryDefaults.Solidify(Cell), _wrapped))
                wrap.Execute().ThrowIfFailed();

            var parts = Own(_parts.ToMesh());
            var wrapped = Own(_wrapped.ToMesh());
            _offsetMesh = Own(new Mesh());
            _offsetMesh.MarkDynamic();
            _roots = new[]
            {
                Show("Parts", parts, new Vector3(-2.3f, 0, 0), materials[0]).transform,
                Show("Wrapped", wrapped, Vector3.zero, materials[1 % materials.Length]).transform,
                Show("Offset", _offsetMesh, new Vector3(2.3f, 0, 0), materials[2 % materials.Length]).transform,
            };
            var wire = Own(new Mesh());
            Wireframe(parts, wire);
            var lines = Show("Wire", wire, Vector3.zero, wireMaterial);
            lines.transform.SetParent(_roots[0], false);

            Label("Overlapping parts", new Vector3(-2.3f, -1.25f, 0));
            Label("Voxel wrap\none closed surface", new Vector3(0, -1.25f, 0));
            _label = Label("", new Vector3(2.3f, -1.25f, 0));
        }

        void Add(PrimitiveKind kind, Vector3 extents, Vector3Int steps, Vector3 position, Quaternion rotation)
        {
            using (var part = AgesMesh.Primitive(kind, extents, steps)) _parts.Append(part, Matrix4x4.TRS(position, rotation, Vector3.one));
        }

        protected override void Tick(float dt)
        {
            float distance = 0.13f * Mathf.Sin(Elapsed * 2 * Mathf.PI / 7);
            var kind = distance >= 0 ? OffsetKind.Dilate : OffsetKind.Contract;
            _watch.Restart();
            using (var request = AgesGeometry.Offset(_wrapped, GeometryDefaults.Offset(kind, Mathf.Max(0.002f, Mathf.Abs(distance)), Cell), _offset))
            {
                var report = request.Execute();
                if (!report.Succeeded)
                {
                    Failures++;
                    report.Log(this);
                }
                else
                {
                    _offset.ToMesh(_offsetMesh);
                }
            }
            _watch.Stop();
            _label.text = $"{(distance >= 0 ? "Grow" : "Shrink")} {Mathf.Abs(distance) * 100:0} cm\n{_watch.Elapsed.TotalMilliseconds:0} ms";
            var turn = Quaternion.Euler(0, Elapsed * 20, 0);
            foreach (var root in _roots) root.localRotation = turn;
        }

        protected override void OnDestroy()
        {
            _parts?.Dispose();
            _wrapped?.Dispose();
            _offset?.Dispose();
            base.OnDestroy();
        }
    }
}
