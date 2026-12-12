// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Water.Tests
{
    public class FlowVolumeTests
    {
        readonly List<GameObject> _objects = new List<GameObject>();
        SimulationMode _mode;

        [SetUp]
        public void SetUp()
        {
            _mode = Physics.simulationMode;
            Physics.simulationMode = SimulationMode.Script;
        }

        [TearDown]
        public void TearDown()
        {
            foreach (var go in _objects) if (go != null) Object.DestroyImmediate(go);
            _objects.Clear();
            Physics.simulationMode = _mode;
        }

        AgesFlowVolume Volume(Vector3 at, float level)
        {
            var go = new GameObject("Flow Volume");
            _objects.Add(go);
            go.transform.position = at;
            var v = go.AddComponent<AgesFlowVolume>();
            v.size = new Vector3(20f, 4f, 20f);
            v.level = level;
            v.flow = new Vector3(0f, 0f, 2f);
            v.edgeFlow = 0.5f;
            return v;
        }

        [Test]
        public void SamplesGiveDepthAndCurrent()
        {
            var v = Volume(Vector3.zero, 0.5f);
            v.transform.rotation = Quaternion.Euler(0f, 90f, 0f);
            Assert.AreEqual(2f, v.SurfaceHeight, 1e-5f);
            Assert.IsTrue(AgesFlowVolume.SampleAll(new Vector3(0f, 0.5f, 0f), out var s));
            Assert.AreEqual(1.5f, s.depth, 1e-4f, "depth below the surface");
            Assert.AreEqual(2f, s.waterDepth, 1e-4f, "water from floor to surface");
            Assert.AreEqual(2f, s.flow.x, 1e-4f, "the current turns with the object's yaw");
            Assert.AreEqual(0f, s.flow.z, 1e-4f);
            Assert.IsTrue(v.Sample(new Vector3(0f, 1f, 9.9f), out var edge));
            Assert.AreEqual(1f, edge.flow.magnitude, 0.02f, "half the current at the edge");
            Assert.IsFalse(v.Sample(new Vector3(0f, 2.5f, 0f), out _), "above the surface");
            Assert.IsFalse(v.Sample(new Vector3(11f, 1f, 0f), out _), "outside the outline");
            v.shape = AgesFlowVolume.Shape.Ellipse;
            Assert.IsFalse(v.Sample(new Vector3(9f, 1f, 9f), out _), "the box's corner is outside an ellipse");
            v.level = 0f;
            Assert.IsFalse(AgesFlowVolume.SampleAll(new Vector3(0f, 0.5f, 0f), out _), "an empty basin has no water");
        }

        [Test]
        public void TheHighestSurfaceWins()
        {
            Volume(Vector3.zero, 0.25f);
            var high = Volume(Vector3.zero, 0.75f);
            Assert.IsTrue(AgesFlowVolume.SampleAll(new Vector3(0f, 0.5f, 0f), out var s));
            Assert.AreSame(high, s.volume);
            Assert.AreEqual(3f, s.surfaceHeight, 1e-4f);
        }

        Rigidbody Box(Vector3 at, float mass)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            _objects.Add(go);
            go.transform.position = at;
            var body = go.AddComponent<Rigidbody>();
            body.mass = mass;
            return body;
        }

        [Test]
        public void LightBodiesFloatAndDriftWhileDenseOnesSink()
        {
            var v = Volume(new Vector3(0f, -4f, 0f), 0.5f); // surface at y = -2
            v.size = new Vector3(200f, 4f, 200f);
            var light = Box(new Vector3(-3f, -1.7f, 0f), 100f); // 1 m³ box, half of it counts: floats a fifth under
            var dense = Box(new Vector3(3f, -2f, 0f), 2000f);
            Physics.SyncTransforms();
            for (int i = 0; i < 300; i++)
            {
                v.PushBodies(0.02f);
                Physics.Simulate(0.02f);
            }
            Assert.AreEqual(-2f, light.position.y, 0.6f, "the light box floats at the surface");
            Assert.Less(Mathf.Abs(light.linearVelocity.y), 0.3f, "and has settled");
            Assert.Greater(light.linearVelocity.z, 1.5f, "the current carries it");
            Assert.Less(dense.position.y, -4f, "the dense box sinks through the floor of the water");
        }
    }
}
