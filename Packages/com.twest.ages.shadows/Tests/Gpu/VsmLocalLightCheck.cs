// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Local lights end to end on the pipeline side: the native library sets up a
// spot or point light, marking allocates its pages from the camera depth, a test
// kernel draws plates into them, and the projected mask is compared with the
// geometry of the shadows.
using System;
using System.Collections.Generic;
using Ages.Shadows.Gpu;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Tests.Gpu
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static unsafe class VsmLocalLightCheck
    {
        const float Radius = 10f;
        static uint s_Frame = 1000;

        public struct Plate
        {
            public Rect XZ;         // world x, z
            public float Height;
        }

        public static string Run(bool waves, bool point, Vector3 lightPosition, float sourceRadius, Plate[] plates,
                                 bool receiverMasks = false)
        {
            using var rig = new VsmRig(16, 16, 1);
            rig.Pipeline.Kernels.UseWaves = waves;
            float depthValue = rig.FillDepthPlane();        // the receiver: y = 0

            var handle = Vsm.Open();
            AgesCore.Check(handle.Api.invalidate_all(handle.Context), "invalidate_all");
            var config = new AgesVsmConfig { size = (uint)sizeof(AgesVsmConfig), version = AgesVsmH.AGES_VSM_CONFIG_VERSION };
            AgesCore.Check(handle.Api.config_defaults(handle.Context, &config), "config_defaults");
            if (receiverMasks) config.flags |= AgesVsmH.AGES_VSM_CFG_RECEIVER_MASK_LOCAL;
            AgesCore.Check(handle.Api.set_config(handle.Context, &config), "set_config");

            AgesVsmViewDesc viewDesc = ViewDesc(rig);
            AgesVsmView view;
            AgesCore.Check(handle.Api.view_create(handle.Context, &viewDesc, &view), "view_create");
            var lightDesc = new AgesVsmLightDesc
            {
                size = (uint)sizeof(AgesVsmLightDesc),
                version = AgesVsmH.AGES_VSM_LIGHT_DESC_VERSION,
                type = point ? AgesVsmH.AGES_VSM_LIGHT_POINT : AgesVsmH.AGES_VSM_LIGHT_SPOT,
                radius = Radius,
                outer_cone_angle = 60f * Mathf.Deg2Rad,
                source_radius = sourceRadius,
                texel_dither_scale = 1f,
                lighting_channel_mask = 0xFFFFFFFFu,
            };
            lightDesc.position[0] = lightPosition.x;
            lightDesc.position[1] = lightPosition.y;
            lightDesc.position[2] = lightPosition.z;
            lightDesc.direction[1] = -1f;
            AgesVsmLight light;
            AgesCore.Check(handle.Api.light_create(handle.Context, &lightDesc, &light), "light_create");
            // No finally around these: after a failed call they fail too and would
            // report that instead. The next begin_frame abandons an unfinished frame.
            string result = Frame(rig, handle, view, light, point, lightPosition, sourceRadius, plates, depthValue);
            if (result == null && receiverMasks && rig.Pipeline.Resources.ReceiverMask[0] == null)
                result = "no receiver mask texture";
            handle.Api.light_destroy(handle.Context, light);
            handle.Api.view_destroy(handle.Context, view);
            handle.Api.invalidate_all(handle.Context);
            return result;
        }

        // A frame has both invalidation phases; with no casters they are empty.
        static void Invalidate(SystemHandle<AgesVsmApi> handle, int phase)
        {
            var info = new AgesVsmInvalidationInfo { size = (uint)sizeof(AgesVsmInvalidationInfo), version = AgesVsmH.AGES_VSM_INVALIDATION_INFO_VERSION };
            AgesCore.Check(handle.Api.invalidation_begin(handle.Context, phase, &info), "invalidation_begin");
            uint count;
            var items = new AgesView { stride = (uint)sizeof(AgesVsmInvalidationItem) };
            AgesCore.Check(handle.Api.invalidation_end(handle.Context, phase, items, &count), "invalidation_end");
        }

        static AgesVsmViewDesc ViewDesc(VsmRig rig)
        {
            var d = new AgesVsmViewDesc
            {
                size = (uint)sizeof(AgesVsmViewDesc),
                version = AgesVsmH.AGES_VSM_VIEW_DESC_VERSION,
                viewport_width = rig.Width,
                viewport_height = rig.Height,
            };
            Vector3 p = rig.Camera.transform.position;
            d.origin[0] = p.x; d.origin[1] = p.y; d.origin[2] = p.z;
            Matrix4x4 view = rig.Camera.worldToCameraMatrix;
            view.m03 = view.m13 = view.m23 = 0;
            Matrix4x4 projection = rig.Camera.projectionMatrix;
            for (int i = 0; i < 16; i++)
            {
                d.world_to_view_rotation[i] = view[i];
                d.view_to_clip[i] = projection[i];
            }
            return d;
        }

        static NativeArray<T> Temp<T>(int count) where T : unmanaged =>
            new NativeArray<T>(Mathf.Max(1, count), Allocator.Temp);

        static AgesView View<T>(NativeArray<T> array, int stride = 0) where T : unmanaged => new AgesView
        {
            data = array.GetUnsafePtr(),
            count = (ulong)(stride == 0 ? array.Length : array.Length * sizeof(T) / stride),
            stride = (uint)(stride == 0 ? sizeof(T) : stride),
        };

        static string Frame(VsmRig rig, SystemHandle<AgesVsmApi> handle, AgesVsmView view, AgesVsmLight light, bool point,
                            Vector3 lightPosition, float sourceRadius, Plate[] plates, float depthValue)
        {
            // ---- the native side of a frame --------------------------------------
            var pair = new AgesVsmViewLight { view = view, light = light };
            var frame = new AgesVsmFrameDesc
            {
                size = (uint)sizeof(AgesVsmFrameDesc), version = AgesVsmH.AGES_VSM_FRAME_DESC_VERSION,
                frame_number = ++s_Frame, pairs = &pair, pair_count = 1,
            };
            var info = new AgesVsmFrameInfo { size = (uint)sizeof(AgesVsmFrameInfo), version = AgesVsmH.AGES_VSM_FRAME_INFO_VERSION };
            var desc = new AgesVsmResourceDesc { size = (uint)sizeof(AgesVsmResourceDesc), version = AgesVsmH.AGES_VSM_RESOURCE_DESC_VERSION };
            var constants = Temp<uint>(AgesVsmConstants.FrameConstantWords);
            NativeArray<uint> ids, bits;
            NativeArray<byte> records;
            NativeArray<AgesVsmNextData> next;
            int recordCount, nextCount, bitCount, vsmId = -1, maps = 0;

            AgesCore.Check(handle.Api.begin_frame(handle.Context, &frame, &info), "begin_frame");
            Invalidate(handle, AgesVsmH.AGES_VSM_PHASE_PRE);
            Invalidate(handle, AgesVsmH.AGES_VSM_PHASE_POST);
            AgesCore.Check(handle.Api.setup_lights_range(handle.Context, 0, info.pair_count, 0), "setup_lights_range");
            AgesCore.Check(handle.Api.commit_setup(handle.Context, &info), "commit_setup");
            AgesCore.Check(handle.Api.get_resource_desc(handle.Context, &desc), "get_resource_desc");
            AgesCore.Check(handle.Api.get_frame_constants(handle.Context, (AgesVsmFrameConstants*)constants.GetUnsafePtr()),
                           "get_frame_constants");

            uint count;
            ids = Temp<uint>((int)info.projection_record_count);
            records = Temp<byte>((int)info.projection_record_count * AgesVsmConstants.ProjectionRecordSize);
            AgesCore.Check(handle.Api.get_projection_records(handle.Context, View(ids),
                View(records, AgesVsmConstants.ProjectionRecordSize), &count), "get_projection_records");
            recordCount = (int)count;
            next = Temp<AgesVsmNextData>((int)info.next_data_count);
            AgesCore.Check(handle.Api.get_next_data(handle.Context, View(next), &count), "get_next_data");
            nextCount = (int)count;
            bits = Temp<uint>((int)info.dynamic_primitive_word_count);
            AgesCore.Check(handle.Api.get_dynamic_primitive_bits(handle.Context, View(bits), &count), "get_dynamic_primitive_bits");
            bitCount = (int)count;
            var bindings = Temp<AgesVsmLightBinding>((int)info.light_binding_count);
            AgesCore.Check(handle.Api.get_light_bindings(handle.Context, View(bindings), &count), "get_light_bindings");
            for (int i = 0; i < count; i++)
                if (bindings[i].light.id == light.id)
                {
                    vsmId = bindings[i].vsm_id;
                    maps = (int)bindings[i].map_count;
                }
            AgesCore.Check(handle.Api.end_frame(handle.Context), "end_frame");
            if (vsmId < 0 || maps != (point ? 6 : 1)) return "binding: id " + vsmId + ", maps " + maps;

            var rows = new Vector4[48];
            for (int face = 0; face < maps; face++)
            {
                int index = -1;
                for (int i = 0; i < recordCount; i++)
                    if (ids[i] == (uint)(vsmId + face)) index = i;
                if (index < 0) return "no projection record for map " + (vsmId + face);
                var floats = records.GetSubArray(index * AgesVsmConstants.ProjectionRecordSize,
                                                 AgesVsmConstants.ProjectionRecordSize).Reinterpret<float>(1);
                for (int row = 0; row < 4; row++)
                {
                    int uvToWorld = 32 + row * 4, worldToUv = 16 + row * 4;
                    rows[face * 8 + row] = new Vector4(floats[uvToWorld], floats[uvToWorld + 1], floats[uvToWorld + 2], floats[uvToWorld + 3]);
                    rows[face * 8 + 4 + row] = new Vector4(floats[worldToUv], floats[worldToUv + 1], floats[worldToUv + 2], floats[worldToUv + 3]);
                }
            }

            // ---- the GPU side -----------------------------------------------------
            desc.generation |= 0x80000000u;             // apart from the rig's own resources
            if (!rig.Pipeline.EnsureResources(desc)) return "EnsureResources failed";
            rig.Context.FrameNumber = frame.frame_number;
            rig.Pipeline.PrepareFrame(rig.Context, new AgesVsmFrameUpload
            {
                Constants = constants,
                ProjectionIds = ids.GetSubArray(0, recordCount),
                ProjectionRecords = records.GetSubArray(0, recordCount * AgesVsmConstants.ProjectionRecordSize),
                NextData = next.GetSubArray(0, nextCount),
                DynamicPrimitiveBits = bits.GetSubArray(0, bitCount),
                PrevGpuDataValid = false,
            });
            rig.Pipeline.PrepareView(rig.View, hasNormals: false);

            var output = new RenderTexture(rig.Width, rig.Height, 0, GraphicsFormat.R8G8B8A8_UNorm) { enableRandomWrite = true };
            output.Create();
            try
            {
                var cmd = new CommandBuffer { name = "vsm local test" };
                rig.Pipeline.StageUpload(cmd);
                rig.Pipeline.StagePageSetup(cmd, rig.Depth, default, false);
                WritePlates(rig, cmd, rows, vsmId, maps, lightPosition, plates);
                rig.Pipeline.StagePostRaster(cmd);
                rig.Pipeline.PrepareLocalLights(new[] { new AgesVsmLocalLight { VsmId = vsmId, Position = lightPosition } });
                rig.Pipeline.StageProjectLocal(cmd, rig.Depth, default, false, output);
                rig.EndFrame(cmd);

                var request = AsyncGPUReadback.Request(output, 0);
                request.WaitForCompletion();
                if (request.hasError) return "readback failed";
                return Compare(rig, request.GetData<Color32>(), lightPosition, sourceRadius, plates, depthValue);
            }
            finally
            {
                output.Release();
                UnityEngine.Object.DestroyImmediate(output);
            }
        }

        static void WritePlates(VsmRig rig, CommandBuffer cmd, Vector4[] rows, int vsmId, int maps, Vector3 light, Plate[] plates)
        {
            var cs = rig.Tests;
            int k = cs.FindKernel("AgesVsmTestWritePlates");
            var r = rig.Pipeline.Resources;
            var rects = new Vector4[2];
            Vector4 heights = Vector4.zero;
            for (int i = 0; i < 2; i++)
            {
                // Shadow translated world: relative to the light.
                Plate p = plates[Mathf.Min(i, plates.Length - 1)];
                rects[i] = new Vector4(p.XZ.xMin - light.x, p.XZ.yMin - light.z, p.XZ.xMax - light.x, p.XZ.yMax - light.z);
                heights[i] = p.Height - light.y;
            }
            cmd.SetComputeConstantBufferParam(cs, AgesVsmShaderIds.Constants, r.Constants[rig.Pipeline.CurrentIndex],
                                              0, AgesVsmConstants.FrameConstantWords * 4);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmPageMetadataIn", r.PageMetadata);
            cmd.SetComputeVectorArrayParam(cs, "_AgesVsmTestFaceRows", rows);
            cmd.SetComputeIntParam(cs, "_AgesVsmTestFirstId", vsmId);
            cmd.SetComputeIntParam(cs, "_AgesVsmTestFaceCount", maps);
            cmd.SetComputeVectorArrayParam(cs, "_AgesVsmTestPlates", rects);
            cmd.SetComputeVectorParam(cs, "_AgesVsmTestPlateHeights", heights);
            cmd.SetComputeIntParam(cs, "_AgesVsmTestOrtho", 0);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            cmd.DispatchCompute(cs, k, 16, 16, r.MaxPages);
        }

        static string Compare(VsmRig rig, NativeArray<Color32> mask, Vector3 light, float sourceRadius, Plate[] plates,
                              float depthValue)
        {
            AgesVsmViewData view = rig.View;
            Matrix4x4 toWorld = view.PixelToTranslatedWorld;
            // Pixels whose shadow ray passes near a plate's edge are not judged.
            float margin = 0.03f + 2f * sourceRadius;
            int lit = 0, litRight = 0, shadowed = 0, shadowedRight = 0, otherChannels = 0;
            for (int y = 0; y < rig.Height; y++)
                for (int x = 0; x < rig.Width; x++)
                {
                    Vector4 h = toWorld * new Vector4(x + 0.5f, y + 0.5f, depthValue, 1f);
                    Vector3 p = new Vector3(h.x, h.y, h.z) / h.w + view.CameraPosition;
                    bool inShadow = false, edge = false;
                    foreach (Plate plate in plates)
                    {
                        Vector3 q = light + (p - light) * ((light.y - plate.Height) / (light.y - p.y));
                        float inside = Mathf.Min(q.x - plate.XZ.xMin, plate.XZ.xMax - q.x,
                                                 q.z - plate.XZ.yMin, plate.XZ.yMax - q.z);
                        inShadow |= inside > margin;
                        edge |= Mathf.Abs(inside) <= margin;
                    }
                    Color32 value = mask[y * rig.Width + x];
                    if (value.g != 255 || value.b != 255 || value.a != 255) otherChannels++;
                    if (inShadow) { shadowed++; if (value.r <= 127) shadowedRight++; }
                    else if (!edge) { lit++; if (value.r > 127) litRight++; }
                }
            Debug.Log($"AGES-INFO local light: lit {litRight}/{lit}, shadowed {shadowedRight}/{shadowed}, source {sourceRadius}");
            if (otherChannels > 0) return otherChannels + " pixels wrote the unused channels";
            if (lit < 500 || shadowed < 500) return "the test view does not cover both: " + lit + " lit, " + shadowed + " shadowed";
            if (litRight < lit * 0.98f) return "lit " + litRight + " of " + lit;
            return shadowedRight < shadowed * 0.98f ? "shadowed " + shadowedRight + " of " + shadowed : null;
        }
    }
}
