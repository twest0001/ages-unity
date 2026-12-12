// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Vfx.Editor
{
    /// <summary>
    /// Batch check: cooks a burst effect that uses most modules, runs it for half a second
    /// and expects every particle alive on the CPU ("AGES-PASS vfx cpu burst") and the same
    /// particles from the compute kernel ("AGES-PASS vfx gpu match"). Then runs the shared
    /// editor audit and, in batch mode, opens each window.
    /// </summary>
    public static unsafe class VfxValidator
    {
        const int Count = 100;

        public static void Run()
        {
            VfxEffect effect = null;
            try
            {
                effect = ScriptableObject.CreateInstance<VfxEffect>();
                effect.emitters.Clear();
                effect.emitters.Add(Emitter());
                Check(effect);
            }
            catch (Exception x)
            {
                Debug.LogError($"AGES-FAIL vfx cpu burst: {x.Message}");
            }
            finally
            {
                if (effect != null) UnityEngine.Object.DestroyImmediate(effect);
            }
            AgesEditorAudit.Print(VfxSystem.Package);
            if (Application.isBatchMode) AgesWindowCapture.OpenEachWindow();
        }

        static VfxEmitter Emitter()
        {
            var e = new VfxEmitter
            {
                rateMin = 0f, rateMax = 0f, lifetimeMin = 2f, lifetimeMax = 3f, maxParticles = 128,
                uniformSize = false, sizeMin = new Vector2(0.1f, 0.2f), sizeMax = new Vector2(0.5f, 0.9f),
                colorMin = Color.red, colorMax = Color.blue, rotationMax = 180f, rotationRateMax = 90f,
                coneVelocity = true, coneAxis = Vector3.up, coneAngle = 60f, coneInnerAngle = 20f, coneSpeedMin = 1f, coneSpeedMax = 4f,
                coneFalloff = 0.5f, gravity = new Vector3(0f, -9.81f, 0f), dragMin = 0.2f, dragMax = 1f,
                useColorOverLife = true, useSizeOverLife = true, useSizeBySpeed = true,
                columns = 4, rows = 4, randomStartFrame = true,
                meshSpinMax = new Vector3(90f, 45f, 180f), useMeshScaleOverLife = true,
            };
            e.shape.type = VfxShapeType.Sphere;
            e.bursts.Clear();
            e.bursts.Add(new VfxBurst { time = 0f, countMin = Count, countMax = Count, probability = 1f });
            return e;
        }

        static void Check(VfxEffect effect)
        {
            if (!VfxSystem.TryOpen()) throw new InvalidOperationException(VfxSystem.Error);
            var handle = VfxSystem.Handle;
            var registered = VfxEffects.Register(effect) ?? throw new InvalidOperationException("effect not registered");
            var wd = new AgesVfxWorldDesc
            {
                size = (uint)sizeof(AgesVfxWorldDesc),
                version = AgesVfxH.AGES_VFX_WORLD_DESC_VERSION,
            };
            AgesVfxWorld world;
            AgesCore.Check(handle.Api.world_create(handle.Context, &wd, &world), "world_create");
            var batches = new NativeArray<AgesVfxBatch>(4, Allocator.Temp);
            var groups = new NativeArray<AgesVfxSpawnGroup>(64, Allocator.Temp);
            var constants = new NativeArray<AgesVfxBatchConstants>(4, Allocator.Temp);
            var particles = new NativeArray<AgesVfxParticle>(128, Allocator.Temp);
            try
            {
                var d = new AgesVfxInstanceDesc
                {
                    size = (uint)sizeof(AgesVfxInstanceDesc),
                    version = AgesVfxH.AGES_VFX_INSTANCE_DESC_VERSION,
                    effect_id = registered.id,
                    seed = 1,
                    transform = new AgesTransform
                    {
                        rot = new AgesQuat { w = 1f },
                        scale = new AgesVec3 { x = 1f, y = 1f, z = 1f },
                    },
                };
                AgesVfxInstance instance;
                AgesCore.Check(handle.Api.instance_create(handle.Context, world, &d, &instance), "instance_create");
                var stats = new AgesVfxFrameStats
                {
                    size = (uint)sizeof(AgesVfxFrameStats),
                    version = AgesVfxH.AGES_VFX_FRAME_STATS_VERSION,
                };
                for (int frame = 0; frame < 30; ++frame)
                {
                    var input = new AgesVfxFrameInput
                    {
                        size = (uint)sizeof(AgesVfxFrameInput),
                        version = AgesVfxH.AGES_VFX_FRAME_INPUT_VERSION,
                        delta_time = 1f / 60f,
                        frame_index = (uint)frame,
                    };
                    AgesCore.Check(handle.Api.world_step(handle.Context, world, &input, &stats), "world_step");
                }
                if (stats.batch_count != 1) throw new InvalidOperationException($"{stats.batch_count} batches");
                AgesView b = AgesCore.View(batches), g = AgesCore.View(groups), c = AgesCore.View(constants);
                AgesCore.Check(handle.Api.world_batches(handle.Context, world, &b, &g, &c), "world_batches");
                int slots = (int)batches[0].slot_count;
                var view = new AgesView
                {
                    data = particles.GetUnsafePtr(),
                    count = (ulong)particles.Length,
                    stride = (uint)sizeof(AgesVfxParticle),
                };
                uint written;
                AgesCore.Check(handle.Api.batch_simulate(handle.Context, world, 0, 0, (uint)slots, &view, &written),
                    "batch_simulate");
                if (written == Count) Debug.Log("AGES-PASS vfx cpu burst");
                else Debug.LogError($"AGES-FAIL vfx cpu burst: {written} particles, expected {Count}");

                if (!SystemInfo.supportsComputeShaders ||
                    SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null)
                {
                    Debug.Log("vfx gpu match not run: no compute device");
                    return;
                }
                string difference = CompareGpu(registered, groups, constants, particles, (int)written, slots);
                if (difference == null) Debug.Log("AGES-PASS vfx gpu match");
                else Debug.LogError("AGES-FAIL vfx gpu match: " + difference);
            }
            finally
            {
                batches.Dispose();
                groups.Dispose();
                constants.Dispose();
                particles.Dispose();
                handle.Api.world_destroy(handle.Context, world);
            }
        }

        // Dispatches batch 0 and compares by particle id; the kernel appends in any order.
        static string CompareGpu(VfxRegisteredEffect effect, NativeArray<AgesVfxSpawnGroup> groups,
                                 NativeArray<AgesVfxBatchConstants> constants, NativeArray<AgesVfxParticle> cpu,
                                 int cpuCount, int slots)
        {
            var shader = Resources.Load<ComputeShader>("AgesVfxSimulate");
            if (shader == null) return "compute shader not found";
            using var groupBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, groups.Length,
                sizeof(AgesVfxSpawnGroup));
            using var constantBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, constants.Length,
                sizeof(AgesVfxBatchConstants));
            using var output = new GraphicsBuffer(GraphicsBuffer.Target.Structured, slots, sizeof(AgesVfxParticle));
            using var args = new GraphicsBuffer(
                GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured, 1,
                GraphicsBuffer.IndirectDrawArgs.size);
            groupBuffer.SetData(groups);
            constantBuffer.SetData(constants);
            var draw = new GraphicsBuffer.IndirectDrawArgs[1];
            args.SetData(draw);

            int kernel = shader.FindKernel("AgesVfxSimulate");
            shader.SetBuffer(kernel, "_AgesVfxEmitters", effect.Emitters);
            shader.SetBuffer(kernel, "_AgesVfxCurves", effect.Curves);
            shader.SetBuffer(kernel, "_AgesVfxGroups", groupBuffer);
            shader.SetBuffer(kernel, "_AgesVfxConstants", constantBuffer);
            shader.SetBuffer(kernel, "_AgesVfxOut", output);
            shader.SetBuffer(kernel, "_AgesVfxArgs", args);
            shader.SetInt("_AgesVfxBatch", 0);
            shader.SetInt("_AgesVfxOutFirst", 0);
            shader.Dispatch(kernel, (slots + 63) / 64, 1, 1);

            args.GetData(draw);
            int gpuCount = (int)draw[0].instanceCount;
            if (gpuCount != cpuCount) return $"{gpuCount} particles on the GPU, {cpuCount} on the CPU";
            var gpu = new AgesVfxParticle[slots];
            output.GetData(gpu);
            var byId = new Dictionary<uint, AgesVfxParticle>();
            for (int i = 0; i < gpuCount; i++) byId[gpu[i].id] = gpu[i];
            for (int i = 0; i < cpuCount; i++)
            {
                AgesVfxParticle a = cpu[i];
                if (!byId.TryGetValue(a.id, out AgesVfxParticle other)) return $"id {a.id} missing on the GPU";
                float* x = (float*)&a, y = (float*)&other;
                for (int k = 0; k < 23; k++) // the floats ahead of id
                    if (Mathf.Abs(x[k] - y[k]) > 1e-3f * (1f + Mathf.Abs(x[k])))
                        return $"id {a.id}, float {k}: CPU {x[k]}, GPU {y[k]}";
            }
            return null;
        }
    }
}
