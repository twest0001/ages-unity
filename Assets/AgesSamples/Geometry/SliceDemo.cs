// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Diagnostics;
using UnityEngine;

namespace Ages.Geometry.Samples
{
    /// <summary>A blade sweeps through a pile of physics objects; each hit piece is cut in two and capped.</summary>
    public sealed class SliceDemo : GeometryDemo
    {
        const float Interval = 1.5f, Sweep = 0.35f, PhysicsStep = 1f / 120f;
        const int MaxPieces = 90;

        readonly List<AgesSlicer> _pieces = new List<AgesSlicer>();
        readonly Stopwatch _watch = new Stopwatch();
        SimulationMode _previous;
        System.Random _random;
        TextMesh _stats;
        Transform _blade;
        Plane _plane;
        float _physicsTime;
        int _cut = -1;
        bool _applied;

        public int Cuts { get; private set; }
        public int Pieces => _pieces.Count;
        public double LastCutMilliseconds { get; private set; }

        protected override void Build()
        {
            _previous = Physics.simulationMode;
            Physics.simulationMode = SimulationMode.Script;
            _random = new System.Random(7);
            // A small wall of blocks with a few round shapes on it.
            for (int level = 0; level < 3; level++)
                for (int i = 0; i < 3 - level; i++)
                    Spawn(PrimitiveKind.Box, new Vector3(0.9f, 0.6f, 0.7f),
                          new Vector3((i - (2 - level) * 0.5f) * 0.95f, 0.3f + level * 0.6f, 0), level);
            Spawn(PrimitiveKind.BoxSphere, new Vector3(0.45f, 0, 0), new Vector3(-1.9f, 0.45f, 0.1f), 1);
            Spawn(PrimitiveKind.Cylinder, new Vector3(0.35f, 1.2f, 0), new Vector3(1.9f, 0.6f, 0), 2);
            Spawn(PrimitiveKind.Capsule, new Vector3(0.25f, 0.5f, 0), new Vector3(0, 2.35f, 0), 0);

            var quad = GameObject.CreatePrimitive(PrimitiveType.Cube);
            quad.name = "Blade";
            Destroy(quad.GetComponent<Collider>());
            quad.transform.SetParent(transform, false);
            quad.transform.localScale = new Vector3(3.6f, 0.006f, 2.2f);
            quad.GetComponent<MeshRenderer>().sharedMaterial = overlayMaterial;
            quad.GetComponent<MeshRenderer>().shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
            _blade = quad.transform;
            _blade.gameObject.SetActive(false);
            _stats = Label("", new Vector3(0, 3.55f, 0), 0.2f);
        }

        void Spawn(PrimitiveKind kind, Vector3 extents, Vector3 position, int material)
        {
            Mesh mesh;
            var steps = kind == PrimitiveKind.Box ? Vector3Int.one : kind == PrimitiveKind.BoxSphere ? new Vector3Int(12, 12, 12) : default;
            using (var shape = AgesMesh.Primitive(kind, extents, steps)) mesh = Own(shape.ToMesh());
            var go = new GameObject(kind.ToString());
            go.SetActive(false);
            go.transform.SetParent(transform, false);
            go.transform.localPosition = position;
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterial = materials[material % materials.Length];
            go.AddComponent<AgesMeshSource>().UpdateCollider = false;
            var slicer = go.AddComponent<AgesSlicer>();
            slicer.CapMaterial = capMaterial;
            var collider = go.AddComponent<MeshCollider>();
            collider.convex = true;
            collider.sharedMesh = mesh;
            go.AddComponent<Rigidbody>().mass = 1;
            go.SetActive(true);
            _pieces.Add(slicer);
        }

        protected override void Tick(float dt)
        {
            _physicsTime += dt;
            while (_physicsTime >= PhysicsStep)
            {
                Physics.Simulate(PhysicsStep);
                _physicsTime -= PhysicsStep;
            }
            int cut = Mathf.FloorToInt(Elapsed / Interval) - 1; // the first interval lets the pile settle
            float phase = Elapsed % Interval;
            if (cut < 0) return;
            if (cut != _cut)
            {
                _cut = cut;
                _applied = false;
                _plane = NextPlane(cut);
            }
            bool sweeping = phase < Sweep;
            _blade.gameObject.SetActive(sweeping || !_applied);
            if (sweeping)
            {
                var along = Vector3.ProjectOnPlane(Vector3.right, _plane.normal).normalized;
                var center = _plane.ClosestPointOnPlane(transform.position + Vector3.up);
                _blade.SetPositionAndRotation(center + along * Mathf.Lerp(-3.2f, 0, phase / Sweep),
                                              Quaternion.LookRotation(Vector3.Cross(along, _plane.normal), _plane.normal));
            }
            if (!_applied && phase >= Sweep * 0.8f)
            {
                _applied = true;
                CutNow(_plane);
            }
        }

        Plane NextPlane(int cut)
        {
            float R() => (float)_random.NextDouble() * 2 - 1;
            // Alternate between slanted, upright and level cuts through where the pile is.
            Vector3 normal = (cut % 3) switch
            {
                0 => new Vector3(0.55f * R(), 1, 0.25f * R()),
                1 => new Vector3(1, 0.35f * R(), 0.3f * R()),
                _ => new Vector3(0.4f * R(), 1, 0.15f * R()),
            };
            var bounds = new Bounds();
            bool any = false;
            foreach (var piece in _pieces)
            {
                var b = piece.GetComponent<Renderer>().bounds;
                if (b.center.magnitude > 5) continue;
                if (any) bounds.Encapsulate(b);
                else bounds = b;
                any = true;
            }
            var point = bounds.center + new Vector3(R() * bounds.extents.x * 0.4f, R() * bounds.extents.y * 0.3f, 0);
            return new Plane(normal.normalized, point);
        }

        /// <summary>Cuts every piece the plane passes through. Returns how many were cut.</summary>
        public int CutNow(Plane plane)
        {
            _watch.Restart();
            int cut = 0;
            var current = _pieces.ToArray();
            foreach (var piece in current)
            {
                if (_pieces.Count >= MaxPieces) break;
                if (piece == null || !piece.gameObject.activeSelf) continue;
                if (piece.GetComponent<Renderer>().bounds.size.magnitude < 0.35f) continue; // too small to cut again
                var other = piece.Slice(plane);
                if (other == null) continue;
                _pieces.Add(other.GetComponent<AgesSlicer>());
                // Throw the halves apart, so the cut and its capped faces can be seen.
                Push(piece.gameObject, plane.normal * 1.3f + Vector3.up * 1.1f);
                Push(other, -plane.normal * 1.3f + Vector3.up * 0.6f);
                cut++;
            }
            _pieces.RemoveAll(p => p == null || !p.gameObject.activeSelf);
            _watch.Stop();
            if (cut > 0)
            {
                Cuts += cut;
                LastCutMilliseconds = _watch.Elapsed.TotalMilliseconds;
                _stats.text = $"{_pieces.Count} pieces    {cut} cut in {LastCutMilliseconds:0.0} ms";
            }
            return cut;
        }

        void Push(GameObject piece, Vector3 velocity)
        {
            if (!piece.activeSelf || !piece.TryGetComponent<Rigidbody>(out var body)) return;
            body.linearVelocity += velocity;
            body.angularVelocity += new Vector3((float)_random.NextDouble() - 0.5f, (float)_random.NextDouble() - 0.5f,
                                                (float)_random.NextDouble() - 0.5f) * 3;
        }

        protected override void OnDestroy()
        {
            Physics.simulationMode = _previous;
            base.OnDestroy();
        }
    }
}
