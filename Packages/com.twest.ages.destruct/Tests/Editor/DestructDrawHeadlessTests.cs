// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Destruct.Tests
{
    /// <summary>
    /// Headless players (-batchmode -nographics) have no compute shaders: DestructDrawBatch.Draw must return
    /// without making a GraphicsBuffer (it threw every frame, which also skipped Placed for the destructibles after it).
    /// </summary>
    public class DestructDrawHeadlessTests
    {
        DestructCollectionAsset _collection;

        [SetUp]
        public void SetUp()
        {
            _collection = ScriptableObject.CreateInstance<DestructCollectionAsset>();
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            _collection.renderMesh = Object.Instantiate(cube.GetComponent<MeshFilter>().sharedMesh);
            Object.DestroyImmediate(cube);
            _collection.nodeCount = 1;
        }

        [TearDown]
        public void TearDown()
        {
            DestructDrawBatch.s_CanDrawOverride = null;
            Object.DestroyImmediate(_collection.renderMesh);
            Object.DestroyImmediate(_collection);
        }

        static void OnePiece(DestructDrawBatch batch, Vector3 at)
        {
            var t = batch.Reserve(1);
            t[0] = new AgesTransform
            {
                rot = new AgesQuat { w = 1f },
                pos = new AgesVec3 { x = at.x, y = at.y, z = at.z },
                scale = new AgesVec3 { x = 1f, y = 1f, z = 1f },
            };
        }

        [Test]
        public void Draw_WithoutComputeShaders_ReturnsWithoutABuffer()
        {
            DestructDrawBatch.s_CanDrawOverride = false;
            using var batch = new DestructDrawBatch();
            OnePiece(batch, new Vector3(1f, 2f, 3f));
            Assert.DoesNotThrow(() => batch.Draw(_collection, 1, 0));
            Assert.IsFalse(batch.HasBuffer, "no GraphicsBuffer may be made without compute shaders");
            // the transforms stay readable for Placed()
            Assert.AreEqual(2f, batch.Transforms[0].pos.y);
        }

        [Test]
        public void Draw_ManyFramesHeadless_NeverThrows()
        {
            DestructDrawBatch.s_CanDrawOverride = false;
            using var batch = new DestructDrawBatch();
            OnePiece(batch, Vector3.zero);
            for (int frame = 0; frame < 100; frame++) batch.Draw(_collection, 1, 0);
            Assert.IsFalse(batch.HasBuffer);
        }

        [Test]
        public void DrawAndPlace_Headless_StillPlacesEveryDestructible()
        {
            DestructDrawBatch.s_CanDrawOverride = false;
            var a = new GameObject("destructible a").AddComponent<AgesDestructible>();
            var b = new GameObject("destructible b").AddComponent<AgesDestructible>();
            try
            {
                using var batch = new DestructDrawBatch();
                var t = batch.Reserve(2);
                t[0] = new AgesTransform { rot = new AgesQuat { w = 1f }, pos = new AgesVec3 { x = 1f }, scale = new AgesVec3 { x = 1f, y = 1f, z = 1f } };
                t[1] = new AgesTransform { rot = new AgesQuat { w = 1f }, pos = new AgesVec3 { x = 2f }, scale = new AgesVec3 { x = 1f, y = 1f, z = 1f } };
                var items = new List<AgesDestructible> { a, b };
                Assert.DoesNotThrow(() => AgesDestructionWorld.DrawAndPlace(batch, _collection, items, 2, 0));
                Assert.AreSame(batch.Transforms, a.PlacedTransforms);
                Assert.AreSame(batch.Transforms, b.PlacedTransforms);
                Assert.AreEqual(0, a.PlacedAt);
                Assert.AreEqual(1, b.PlacedAt);
                Assert.AreEqual(2f, b.PlacedTransforms[b.PlacedAt].pos.x);
                Assert.IsFalse(batch.HasBuffer);
            }
            finally
            {
                Object.DestroyImmediate(a.gameObject);
                Object.DestroyImmediate(b.gameObject);
            }
        }

        [Test]
        public void CanDraw_FollowsTheHardware()
        {
            DestructDrawBatch.s_CanDrawOverride = null;
            bool expected = SystemInfo.supportsComputeShaders && SystemInfo.graphicsDeviceType != GraphicsDeviceType.Null;
            Assert.AreEqual(expected, DestructDrawBatch.CanDraw);
        }
    }
}
