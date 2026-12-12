// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The frame source contract on the CPU: record counts, culling, the
// previous-frame mapping and history validity. Runs against the managed
// stand-in, and against the native source once AGES_MANYLIGHT_NATIVE is on.
using System;
using System.Collections.Generic;
using NUnit.Framework;
using Unity.Mathematics;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.ManyLight.Tests
{
#if AGES_MANYLIGHT_NATIVE
    [TestFixture(typeof(AgesManyLightNativeSource))]
#endif
    [TestFixture(typeof(AgesManyLightManagedSource))]
    public sealed class FrameSourceTests<TSource> where TSource : IAgesManyLightFrameSource, IDisposable, new()
    {
        readonly List<GameObject> _objects = new List<GameObject>();
        TSource _source;
        Camera _camera;

        [SetUp]
        public void SetUp()
        {
            Assume.That(AgesManyLightSource.All, Is.Empty, "the open scene already has many-light sources");
            _source = new TSource();
            var go = new GameObject("camera");
            _objects.Add(go);
            _camera = go.AddComponent<Camera>();
            _camera.nearClipPlane = 0.1f;
            _camera.farClipPlane = 1000f;
            _camera.enabled = false;
        }

        [TearDown]
        public void TearDown()
        {
            _source.Dispose();
            foreach (var go in _objects) Object.DestroyImmediate(go);
            _objects.Clear();
        }

        AgesManyLightSource Add(Vector3 position)
        {
            var go = new GameObject("light");
            _objects.Add(go);
            go.transform.position = position;
            var light = go.AddComponent<AgesManyLightSource>();
            light.range = 2f;
            return light;
        }

        AgesManyLightFrame Build()
        {
            Assert.IsTrue(_source.TryBuildFrame(_camera, 640, 360, out var frame));
            return frame;
        }

        static uint[] Read(GraphicsBuffer buffer, int count)
        {
            var data = new uint[count];
            buffer.GetData(data, 0, 0, count);
            return data;
        }

        [Test]
        public void CullsLightsBehindTheCamera()
        {
            Add(new Vector3(0f, 0f, 5f));
            Add(new Vector3(0f, 0f, -20f));
            Assert.AreEqual(1, Build().constants.counts.x);
        }

        [Test]
        public void MapsRecordsToThePreviousFrame()
        {
            Add(new Vector3(0f, 0f, 5f));
            Add(new Vector3(1f, 0f, 5f));

            var first = Build();
            Assert.IsTrue(first.resetHistory);
            CollectionAssert.AreEqual(new[] { uint.MaxValue, uint.MaxValue }, Read(first.prevIndex, 2));

            var second = Build();
            Assert.IsFalse(second.resetHistory);
            Assert.AreNotEqual(0, second.constants.counts.z & AgesManyLightGpuConstants.HistoryValid);
            CollectionAssert.AreEquivalent(new uint[] { 0, 1 }, Read(second.prevIndex, 2));
        }

        [Test]
        public void ConstantsDescribeTheView()
        {
            Add(new Vector3(0f, 0f, 5f));
            var c = Build().constants;
            Assert.AreEqual(new Vector4(640f, 360f, 1f / 640f, 1f / 360f), c.viewSize);
            Assert.AreEqual(new int4(2, 2, 2, 2), c.sampleLayout); // default: half resolution, 4 samples
            Assert.AreEqual(320f, c.downsampledSize.x);
            Assert.AreEqual(1 + new AgesManyLightQuality().maxLightsPerCell, c.grid.w);
        }
    }
}
