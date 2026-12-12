// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Reflection;
using System.Threading;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Wind.Tests
{
    public class WindVortexTests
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

        WindVortex Vortex()
        {
            var go = new GameObject("Vortex");
            _objects.Add(go);
            var v = go.AddComponent<WindVortex>();
            v.coreRadius = 6f;
            v.radius = 40f;
            v.height = 60f;
            v.swirlSpeed = 45f;
            v.inflowSpeed = 12f;
            v.updraftSpeed = 20f;
            return v;
        }

        [Test]
        public void TheAirTurnsFastestAtTheCoreAndFallsOffOutside()
        {
            var v = Vortex();
            var atCore = v.Velocity(new Vector3(6f, 10f, 0f));
            Assert.AreEqual(45f, atCore.z, 0.01f, "swirl speed at the core radius, counter-clockwise seen from above");
            Assert.AreEqual(-12f, atCore.x, 0.01f, "inflow towards the axis");
            Assert.AreEqual(10f, atCore.y, 0.01f, "half the updraft at the core radius");
            Assert.AreEqual(22.5f, v.Velocity(new Vector3(12f, 10f, 0f)).z, 0.01f, "speed falls as 1/r outside the core");
            Assert.AreEqual(22.5f, v.Velocity(new Vector3(3f, 10f, 0f)).z, 0.01f, "solid-body turning inside the core");
            Assert.AreEqual(20f, v.Velocity(new Vector3(0f, 10f, 0f)).y, 0.01f, "full updraft on the axis");
            Assert.AreEqual(Vector3.zero, v.Velocity(new Vector3(41f, 10f, 0f)), "nothing beyond the reach");
            Assert.AreEqual(Vector3.zero, v.Velocity(new Vector3(6f, -1f, 0f)), "nothing below the object");
            Assert.AreEqual(Vector3.zero, v.Velocity(new Vector3(6f, 61f, 0f)), "nothing above the funnel");
            v.counterClockwise = false;
            Assert.AreEqual(-45f, v.Velocity(new Vector3(6f, 10f, 0f)).z, 0.01f, "clockwise turns the other way");
            v.strength = 0.5f;
            Assert.AreEqual(-22.5f, v.Velocity(new Vector3(6f, 10f, 0f)).z, 0.01f, "strength scales the speeds");
        }

        [Test]
        public void SampleAddsEveryEnabledVortex()
        {
            var a = Vortex();
            var b = Vortex();
            var p = new Vector3(6f, 10f, 0f);
            Assert.AreEqual(2f * a.Velocity(p).z, WindVortex.Sample(p).z, 0.01f);
            b.enabled = false;
            Assert.AreEqual(a.Velocity(p).z, WindVortex.Sample(p).z, 0.01f);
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
        public void LightBodiesArePulledInAndLiftedWhileHeavyOnesStay()
        {
            var v = Vortex();
            var far = Box(new Vector3(30f, 3f, 0f), 10f);
            var near = Box(new Vector3(0f, 3f, 4f), 10f);
            var heavy = Box(new Vector3(-14f, 3f, 0f), 20000f);
            Physics.SyncTransforms();
            float highest = near.position.y;
            for (int i = 0; i < 100; i++)
            {
                v.PushBodies();
                Physics.Simulate(0.02f);
                highest = Mathf.Max(highest, near.position.y);
            }
            var p = far.position;
            Assert.Less(new Vector2(p.x, p.z).magnitude, 29.5f, "the inflow draws a light box in from the edge");
            Assert.Greater(Mathf.Abs(far.linearVelocity.z), 2f, "and swings it round");
            Assert.Greater(highest, 4f, "a light box near the core is lifted");
            Assert.Less(heavy.position.y, 0f, "the heavy box falls: the vortex cannot hold it up");
            var h = heavy.position;
            Assert.Greater(new Vector2(h.x, h.z).magnitude, 13.5f, "and it is barely moved sideways");
        }

        [Test]
        public void WithoutAChangeLimitTheWindWorldFollowsTheSpeedAtOnce()
        {
            var go = new GameObject("Wind World");
            _objects.Add(go);
            var world = go.AddComponent<WindWorld>();
            if (WindWorld.Main != world) Assert.Ignore("another Wind World is the main one in this scene");
            var update = typeof(WindWorld).GetMethod("Update", BindingFlags.Instance | BindingFlags.NonPublic);
            var late = typeof(WindWorld).GetMethod("LateUpdate", BindingFlags.Instance | BindingFlags.NonPublic);
            void Frame()
            {
                Thread.Sleep(20);
                update.Invoke(world, null);
                late.Invoke(world, null);
            }
            world.speed = 5f;
            Frame();
            Frame();
            Assert.IsTrue(world.IsRunning, "the wind world runs");
            Assert.IsTrue(world.Sample(Vector3.zero, out var calm));
            Assert.AreEqual(5f, calm.magnitude, 0.05f);

            world.speed = 40f;
            Frame();
            Assert.IsTrue(world.Sample(Vector3.zero, out var slewed));
            Assert.Less(slewed.magnitude, 6.5f, "the default limit of 10 m/s per second holds the speed back");

            world.speedChangeRate = 0f;
            Frame();
            Assert.IsTrue(world.Sample(Vector3.zero, out var free));
            Assert.AreEqual(40f, free.magnitude, 0.05f, "with no limit the speed is reached in one frame");
        }
    }
}
