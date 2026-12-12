// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Hair.Editor;
using NUnit.Framework;
using Unity.Collections;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Hair.Tests
{
    /// <summary>The Unity round trip: cook, register, simulate through the generated binding.</summary>
    public sealed unsafe class HairTests
    {
        const ulong Id = ulong.MaxValue - 2;
        AgesHairGroom _groom;
        AgesHairInstance _instance;
        NativeArray<AgesHairGpuGuideDelta> _deltas;

        [SetUp]
        public void SetUp()
        {
            Assert.IsTrue(HairSystem.TryOpen(), HairSystem.Error);
            var mesh = Resources.GetBuiltinResource<Mesh>("Cube.fbx");
            _groom = HairGenerator.Grow(mesh, 64, 0.2f, 8, 1);
            _groom.Cook();

            var handle = HairSystem.Handle;
            handle.Complete();
            fixed (byte* p = _groom.Cooked)
                AgesCore.Check(handle.Api.asset_register(handle.Context, Id, p, (ulong)_groom.Cooked.Length), "asset_register");
            var desc = new AgesHairInstanceDesc
            {
                size = (uint)sizeof(AgesHairInstanceDesc), version = AgesHairH.AGES_HAIR_STRUCT_VERSION, groom = Id,
            };
            AgesHairInstance instance;
            AgesCore.Check(handle.Api.instance_create(handle.Context, &desc, &instance), "instance_create");
            _instance = instance;
            var info = new AgesHairInstanceInfo
            {
                size = (uint)sizeof(AgesHairInstanceInfo), version = AgesHairH.AGES_HAIR_STRUCT_VERSION,
            };
            AgesCore.Check(handle.Api.instance_info(handle.Context, instance, &info), "instance_info");
            _deltas = new NativeArray<AgesHairGpuGuideDelta>((int)info.guide_point_count, Allocator.Persistent);
        }

        [TearDown]
        public void TearDown()
        {
            var handle = HairSystem.Handle;
            if (_instance.id != 0) handle.Api.instance_destroy(handle.Context, _instance);
            _instance = default;
            handle.Api.asset_unregister(handle.Context, Id);
            if (_deltas.IsCreated) _deltas.Dispose();
            Object.DestroyImmediate(_groom);
        }

        void Step(uint flags)
        {
            var handle = HairSystem.Handle;
            var input = new AgesHairFrameInput
            {
                instance = _instance,
                flags = flags,
                dt = 1f / 60f,
                transform = new AgesTransform
                {
                    rot = new AgesQuat { w = 1f },
                    scale = new AgesVec3 { x = 1f, y = 1f, z = 1f },
                },
                out_deltas = AgesCore.View(_deltas),
            };
            var info = new AgesHairFrameInfo
            {
                size = (uint)sizeof(AgesHairFrameInfo), version = AgesHairH.AGES_HAIR_STRUCT_VERSION,
            };
            AgesCore.Check(handle.Api.frame_begin(handle.Context, &input, 1u, &info), "frame_begin");
            AgesCore.Check(handle.Api.simulate_range(handle.Context, 0u, info.item_count), "simulate_range");
            AgesCore.Check(handle.Api.frame_end(handle.Context, null), "frame_end");
        }

        float LargestDelta()
        {
            float largest = 0f;
            for (int i = 0; i < _deltas.Length; i++)
            {
                var d = _deltas[i];
                largest = Math.Max(largest, new Vector3(d.delta[0], d.delta[1], d.delta[2]).magnitude);
            }
            return largest;
        }

        [Test]
        public void WithoutSimulationTheGuidesStayAtRest()
        {
            for (int i = 0; i < 10; i++) Step(0u);
            Assert.AreEqual(0f, LargestDelta(), 1e-6f);
        }

        [Test]
        public void GravityMovesTheStrandsWithoutStretchingThemAway()
        {
            for (int i = 0; i < 90; i++) Step(AgesHairH.AGES_HAIR_FRAME_SIMULATE);
            float largest = LargestDelta();
            Assert.Greater(largest, 1e-4f, "nothing moved");
            Assert.Less(largest, 0.41f, "farther than twice the strand length");
        }
    }
}
