// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using NUnit.Framework;
using UnityEngine;

namespace Ages.Destruct.Tests
{
    /// <summary>
    /// A group whose pieces did not move since the last upload is drawn from the buffer it already has: the upload and
    /// the bounds walk are skipped. These check the "did it move" test and that the bounds are the same as before.
    /// </summary>
    public class DestructDrawUploadTests
    {
        static AgesTransform Piece(float x, float y, float z, float s = 1f) => new AgesTransform
        {
            rot = new AgesQuat { w = 1f },
            pos = new AgesVec3 { x = x, y = y, z = z },
            scale = new AgesVec3 { x = s, y = s, z = s },
        };

        [Test]
        public void SameAsUploaded_TrueOnlyUntilAPieceMoves()
        {
            using var batch = new DestructDrawBatch();
            var t = batch.Reserve(3);
            t[0] = Piece(1, 2, 3); t[1] = Piece(4, 5, 6); t[2] = Piece(7, 8, 9);
            Assert.IsFalse(batch.SameAsUploaded(3), "nothing uploaded yet");
            batch.Remember(3);
            Assert.IsTrue(batch.SameAsUploaded(3));
            Assert.IsFalse(batch.SameAsUploaded(2), "a different piece count must upload");
            t[1].pos.y += 0.001f;
            Assert.IsFalse(batch.SameAsUploaded(3), "a moved piece must upload");
            batch.Remember(3);
            Assert.IsTrue(batch.SameAsUploaded(3));
            batch.Dispose();
            Assert.IsFalse(batch.SameAsUploaded(3), "a disposed buffer holds nothing");
        }

        [Test]
        public void Bounds_MatchTheEncapsulatedPieceBounds()
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = cube.GetComponent<MeshFilter>().sharedMesh;
            try
            {
                using var batch = new DestructDrawBatch();
                var rng = new System.Random(7);
                const int n = 200;
                var t = batch.Reserve(n);
                for (int i = 0; i < n; i++)
                    t[i] = Piece((float)rng.NextDouble() * 40f - 20f, (float)rng.NextDouble() * 10f, (float)rng.NextDouble() * 40f - 20f,
                                 i % 17 == 0 ? 0f : (float)rng.NextDouble() * 2f);   // some removed pieces (scale 0)
                Assert.IsTrue(batch.Bounds(mesh, n, out var got));
                // the old way: one Bounds per piece, encapsulated
                var local = mesh.bounds;
                float size = local.extents.magnitude * 2, extent = local.center.magnitude;
                Bounds want = default; bool any = false;
                for (int i = 0; i < n; i++)
                {
                    var sc = t[i].scale;
                    float k = Mathf.Max(sc.x, Mathf.Max(sc.y, sc.z));
                    if (k <= 0) continue;
                    var piece = new Bounds(new Vector3(t[i].pos.x, t[i].pos.y, t[i].pos.z), Vector3.one * (size + 2 * extent) * k);
                    if (any) want.Encapsulate(piece); else want = piece;
                    any = true;
                }
                Assert.That(Vector3.Distance(want.min, got.min), Is.LessThan(1e-4f));
                Assert.That(Vector3.Distance(want.max, got.max), Is.LessThan(1e-4f));
                for (int i = 0; i < n; i++) t[i].scale = default;
                Assert.IsFalse(batch.Bounds(mesh, n, out _), "no live piece, nothing to draw");
            }
            finally { Object.DestroyImmediate(cube); }
        }
    }
}
