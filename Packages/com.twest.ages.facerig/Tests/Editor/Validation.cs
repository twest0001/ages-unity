// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch entry: -executeMethod Ages.Facerig.EditorTests.Validation.Run
using System;
using Ages.EditorKit;
using Ages.Facerig.EditorTools;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEditor;
using UnityEngine;

namespace Ages.Facerig.EditorTests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class Validation
    {
        const int Count = 100;
        static int s_Failed;

        static void Check(string name, bool ok, string detail = "")
        {
            if (ok) Debug.Log($"AGES-PASS facerig.{name}");
            else
            {
                s_Failed++;
                Debug.Log($"AGES-FAIL facerig.{name} {detail}");
            }
        }

        static void Item(string name, Func<bool> body)
        {
            try { Check(name, body()); }
            catch (Exception e)
            {
                Debug.LogException(e);
                Check(name, false, e.Message);
            }
        }

        struct EvaluateJob : IJobParallelFor
        {
            [Unity.Collections.LowLevel.Unsafe.NativeDisableUnsafePtrRestriction] public AgesFacerigFrame* Frame;

            public void Execute(int index)
            {
                ref var slot = ref AgesFacerigLibrary.Slot.Data;
                slot.api.evaluate_range(slot.ctx, Frame, (uint)index, (uint)index + 1, 0);
            }
        }

        [MenuItem("Window/AGES/Face Rig/Run Validator")]
        public static void Run()
        {
            int failed = Checks();
            if (Application.isBatchMode) EditorApplication.Exit(failed == 0 ? 0 : 1);
        }

        /// <summary>Runs every item and returns how many failed (for a combined batch run).</summary>
        public static int Checks()
        {
            s_Failed = 0;
            Item("layouts", Layouts);
            Item("jobs_100", Jobs);
            Item("pose_drivers", PoseDrivers);
            Item("apply_and_hot_swap", ApplyAndSwap);
            if (!AgesEditorAudit.Print("com.twest.ages.facerig")) s_Failed++;
            Debug.Log(s_Failed == 0 ? "AGES-PASS facerig" : $"AGES-FAIL facerig: {s_Failed} items");
            return s_Failed;
        }

        static bool Layouts()
        {
            bool ok = true;
            foreach (var (name, type, size) in AgesFacerigH.Structs)
            {
                if (size == 0 || UnsafeUtility.SizeOf(type) == size) continue;
                Debug.Log($"  {name}: {UnsafeUtility.SizeOf(type)} bytes, header says {size}");
                ok = false;
            }
            return ok;
        }

        static bool Near(float a, float b) => Mathf.Abs(a - b) < 1e-5f;

        // GUI jaw 0.5, brow -0.5, smile 1 on the sample rig, worked out by hand.
        static bool Jobs()
        {
            var handle = AgesFacerigLibrary.Handle;
            ulong id = AgesFacerigLibrary.Register(FaceRigSample.Description().Cook());
            var instances = new NativeArray<AgesFacerigInstance>(Count, Allocator.TempJob);
            var joints = new NativeArray<AgesTransform>(Count * 3, Allocator.TempJob);
            var blends = new NativeArray<float>(Count * 2, Allocator.TempJob);
            var jointAt = new NativeArray<uint>(Count, Allocator.TempJob);
            var blendAt = new NativeArray<uint>(Count, Allocator.TempJob);
            var results = new NativeArray<int>(Count, Allocator.TempJob);
            var frame = new NativeArray<AgesFacerigFrame>(1, Allocator.TempJob);
            int created = 0;
            try
            {
                float* gui = stackalloc float[3] { 0.5f, -0.5f, 1f };
                for (int i = 0; i < Count; i++)
                {
                    var desc = new AgesFacerigInstanceDesc
                    {
                        size = (uint)sizeof(AgesFacerigInstanceDesc),
                        version = AgesFacerigH.AGES_FACERIG_INSTANCE_DESC_VERSION,
                        rig = id,
                        lod = (uint)(i % 2),
                    };
                    AgesFacerigInstance instance;
                    AgesCore.Check(handle.Api.instance_create(handle.Context, &desc, &instance), "instance_create");
                    instances[i] = instance;
                    created++;
                    AgesCore.Check(handle.Api.instance_set_controls(handle.Context, instance,
                        AgesFacerigH.AGES_FACERIG_KIND_GUI_CONTROL, null, gui, 3), "instance_set_controls");
                    jointAt[i] = (uint)(i * 3);
                    blendAt[i] = (uint)(i * 2);
                }
                frame[0] = new AgesFacerigFrame
                {
                    size = (uint)sizeof(AgesFacerigFrame),
                    version = AgesFacerigH.AGES_FACERIG_FRAME_VERSION,
                    instance_count = Count,
                    instances = (AgesFacerigInstance*)instances.GetUnsafePtr(),
                    joints = (AgesTransform*)joints.GetUnsafePtr(),
                    joint_offsets = (uint*)jointAt.GetUnsafePtr(),
                    blend_weights = (float*)blends.GetUnsafePtr(),
                    blend_offsets = (uint*)blendAt.GetUnsafePtr(),
                    results = (int*)results.GetUnsafePtr(),
                };
                var job = new EvaluateJob { Frame = (AgesFacerigFrame*)frame.GetUnsafePtr() }.Schedule(Count, 4);
                handle.AddDependency(job);
                handle.Complete();
                for (int i = 0; i < Count; i++)
                {
                    bool fine = i % 2 == 0;
                    if (results[i] != 0 ||
                        !Near(joints[i * 3 + 1].rot.x, Mathf.Sin(0.1125f)) ||
                        !Near(joints[i * 3 + 2].pos.y, fine ? -0.004f : 0f) ||
                        !Near(blends[i * 2], 1f) || !Near(blends[i * 2 + 1], fine ? 0.5f : 0f))
                        return false;
                }
                return true;
            }
            finally
            {
                for (int i = 0; i < created; i++) handle.Api.instance_destroy(handle.Context, instances[i]);
                frame.Dispose();
                instances.Dispose();
                joints.Dispose();
                blends.Dispose();
                jointAt.Dispose();
                blendAt.Dispose();
                results.Dispose();
            }
        }

        // Two linear poses at x = 0 and x = 1, so x = 0.25 weighs them 0.75 and 0.25.
        static bool PoseDrivers()
        {
            var d = new FaceRigDescription
            {
                rawNames = new[] { "x" },
                poseControlCount = 2,
                lodPoseSolverCounts = new[] { 1u },
            };
            d.poses.Add(new FaceRigDescription.DriverPose { outputs = new ushort[] { 1 }, weights = new[] { 1f } });
            d.poses.Add(new FaceRigDescription.DriverPose { outputs = new ushort[] { 2 }, weights = new[] { 2f } });
            d.poseSolvers.Add(new FaceRigDescription.PoseSolver
            {
                inputs = new ushort[] { 0 },
                poses = new ushort[] { 0, 1 },
                targets = new[] { 0f, 1f },
                kernel = FaceRigDescription.PoseKernel.Linear,
            });
            var handle = AgesFacerigLibrary.Handle;
            var desc = new AgesFacerigInstanceDesc
            {
                size = (uint)sizeof(AgesFacerigInstanceDesc),
                version = AgesFacerigH.AGES_FACERIG_INSTANCE_DESC_VERSION,
                rig = AgesFacerigLibrary.Register(d.Cook()),
            };
            AgesFacerigInstance instance;
            AgesCore.Check(handle.Api.instance_create(handle.Context, &desc, &instance), "instance_create");
            try
            {
                float x = 0.25f;
                AgesCore.Check(handle.Api.instance_set_controls(handle.Context, instance,
                    AgesFacerigH.AGES_FACERIG_KIND_RAW_CONTROL, null, &x, 1), "instance_set_controls");
                int result = 1;
                var frame = new AgesFacerigFrame
                {
                    size = (uint)sizeof(AgesFacerigFrame),
                    version = AgesFacerigH.AGES_FACERIG_FRAME_VERSION,
                    instance_count = 1,
                    instances = &instance,
                    results = &result,
                };
                handle.Api.evaluate_range(handle.Context, &frame, 0, 1, 0);
                float* values = stackalloc float[2];
                uint count;
                AgesCore.Check(handle.Api.instance_get_values(handle.Context, instance,
                    AgesFacerigH.AGES_FACERIG_STAGE_POSE, values, 2, &count), "instance_get_values");
                return result == 0 && count == 2 && Near(values[0], 0.75f) && Near(values[1], 0.5f);
            }
            finally { handle.Api.instance_destroy(handle.Context, instance); }
        }

        static bool ApplyAndSwap()
        {
            var (rig, mesh) = FaceRigSample.CreateData();
            var shader = Shader.Find("Hidden/InternalErrorShader");
            var material = new Material(shader);
            var face = FaceRigSample.Build(rig, mesh, material);
            try
            {
                face.SetGui("ctl_jaw", 0.5f);
                face.SetGui("ctl_brow", -0.5f);
                face.SetGui("ctl_smile", 1f);
                if (!Applied(face)) return false;
                var record = HotSwap.Swap(AgesFacerigH.AGES_FACERIG_SYSTEM_NAME);
                if (record == null || !record.Succeeded) return false;
                face.RestoreBindPose();
                return Applied(face);
            }
            finally
            {
                face.Release();
                UnityEngine.Object.DestroyImmediate(face.gameObject);
                UnityEngine.Object.DestroyImmediate(material);
                UnityEngine.Object.DestroyImmediate(mesh);
                UnityEngine.Object.DestroyImmediate(rig);
            }
        }

        static bool Applied(AgesFaceRig face)
        {
            if (!FaceRigSystem.EvaluateImmediate(face)) return false;
            var jaw = face.joints[1].target;
            var brow = face.joints[2].target;
            var body = face.renderers[0];
            return Near(jaw.localRotation.x, Mathf.Sin(0.1125f)) &&
                   Near(brow.localPosition.y, face.joints[2].position.y - 0.004f) &&
                   Near(body.GetBlendShapeWeight(0) / 100f, 1f) && Near(body.GetBlendShapeWeight(1) / 100f, 0.5f);
        }
    }
}
