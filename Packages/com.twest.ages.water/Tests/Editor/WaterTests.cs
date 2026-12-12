// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using NUnit.Framework;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Water.Tests
{
    public unsafe class WaterTests
    {
        // The sizes asserted in ages_water.h.
        [Test]
        public void StructSizesMatchTheHeader()
        {
            Assert.AreEqual(32, UnsafeUtility.SizeOf<AgesWaterWorldDesc>());
            Assert.AreEqual(24, UnsafeUtility.SizeOf<AgesWaterWave>());
            Assert.AreEqual(64, UnsafeUtility.SizeOf<AgesWaterWaveGen>());
            Assert.AreEqual(40, UnsafeUtility.SizeOf<AgesWaterTerrainDesc>());
            Assert.AreEqual(48, UnsafeUtility.SizeOf<AgesWaterSplinePoint>());
            Assert.AreEqual(88, UnsafeUtility.SizeOf<AgesWaterBodyDesc>());
            Assert.AreEqual(56, UnsafeUtility.SizeOf<AgesWaterExclusion>());
            Assert.AreEqual(64, UnsafeUtility.SizeOf<AgesWaterSample>());
            Assert.AreEqual(80, UnsafeUtility.SizeOf<AgesWaterShape>());
            Assert.AreEqual(112, UnsafeUtility.SizeOf<AgesWaterBuoyancy>());
            Assert.AreEqual(160, UnsafeUtility.SizeOf<AgesWaterFloaterDesc>());
            Assert.AreEqual(104, UnsafeUtility.SizeOf<AgesWaterFloaterState>());
            Assert.AreEqual(88, UnsafeUtility.SizeOf<AgesWaterFloaterResult>());
            Assert.AreEqual(40, UnsafeUtility.SizeOf<AgesWaterTile>());
        }

        [Test]
        public void InertiaMovesIntoTheBodyAxes()
        {
            var d = WaterBodyAdapters.BodyAxisInertia(new Vector3(1f, 2f, 3f), Quaternion.Euler(0f, 90f, 0f));
            Assert.That(Vector3.Distance(d, new Vector3(3f, 2f, 1f)), Is.LessThan(1e-4f));
        }

        [Test]
        public void ALakeHoldsWaterAndPushesAPontoonUp()
        {
            Assert.IsTrue(WaterSystem.TryOpen(), WaterSystem.Error);
            var handle = WaterSystem.Handle;
            handle.Complete();
            ref var api = ref handle.Api;
            var ctx = handle.Context;

            var worldDesc = new AgesWaterWorldDesc { size = (uint)sizeof(AgesWaterWorldDesc), version = AgesWaterH.AGES_WATER_WORLD_DESC_VERSION };
            AgesCore.Check(api.default_world(ctx, &worldDesc), "default_world");
            AgesWaterWorld world;
            AgesCore.Check(api.world_create(ctx, &worldDesc, &world), "world_create");
            try
            {
                var points = stackalloc AgesWaterSplinePoint[4];
                var corners = new[] { new Vector3(-20, 0, -20), new Vector3(-20, 0, 20), new Vector3(20, 0, 20), new Vector3(20, 0, -20) };
                for (int i = 0; i < 4; ++i) points[i] = new AgesWaterSplinePoint { position = WaterSystem.V(corners[i]), depth = 5f };

                var body = new AgesWaterBodyDesc { size = (uint)sizeof(AgesWaterBodyDesc), version = AgesWaterH.AGES_WATER_BODY_DESC_VERSION };
                AgesCore.Check(api.default_body(ctx, AgesWaterH.AGES_WATER_BODY_LAKE, &body), "default_body");
                body.points = points;
                body.point_count = 4;
                AgesWaterBody lake;
                AgesCore.Check(api.body_create(ctx, world, &body, &lake), "body_create");

                var p = WaterSystem.V(new Vector3(0f, -1f, 0f));
                AgesWaterSample sample;
                AgesCore.Check(api.query(ctx, world, 0.0, &p, 1, 0, &sample), "query");
                Assert.AreEqual(1f, sample.immersion, 1e-3f);

                var pontoon = new AgesWaterPontoon { radius = 0.5f };
                var floaterDesc = new AgesWaterFloaterDesc
                {
                    size = (uint)sizeof(AgesWaterFloaterDesc), version = AgesWaterH.AGES_WATER_FLOATER_DESC_VERSION,
                    mode = AgesWaterH.AGES_WATER_FLOATER_PONTOONS, pontoon_count = 1, pontoons = &pontoon,
                    buoyancy = BuoyancySettings.Default.ToNative(1),
                };
                AgesWaterFloater floater;
                AgesCore.Check(api.floater_create(ctx, world, &floaterDesc, &floater), "floater_create");

                var state = new AgesWaterFloaterState
                {
                    floater = floater, rotation = WaterSystem.Q(Quaternion.identity), mass_kg = 100f,
                    inertia = WaterSystem.V(Vector3.one * 10f),
                };
                AgesWaterFloaterResult result;
                AgesCore.Check(api.step_begin(ctx, world, 0.0, 0.02f, &state, 1), "step_begin");
                AgesCore.Check(api.step_range(ctx, world, 0, 1, &result), "step_range");
                AgesCore.Check(api.step_end(ctx, world), "step_end");
                Assert.Greater(result.force.y, 0f);
                Assert.AreEqual(1u, result.entered_mask);
            }
            finally { api.world_destroy(ctx, world); }
        }
    }
}
