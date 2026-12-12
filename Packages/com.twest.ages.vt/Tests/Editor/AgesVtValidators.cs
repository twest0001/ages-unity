// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Vt.Tests
{
    /// <summary>
    /// Checks of DESIGN section 12 that need no GPU (vt.bindings and the CPU side of
    /// vt.pagetable). Each prints AGES-PASS or AGES-FAIL; batch mode exits non-zero.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class AgesVtValidators
    {
        static int s_Failures;

        [MenuItem("Tools/AGES/Virtual Texturing/Run Validators")]
        public static void RunAll()
        {
            s_Failures = 0;
            Run("vt.bindings", Bindings);
            Run("vt.pagetable.cpu", FirstUpdate);
            Debug.Log(s_Failures == 0 ? "AGES-PASS vt unity: all checks" : $"AGES-FAIL vt unity: {s_Failures} check(s)");
            if (s_Failures != 0 && Application.isBatchMode) EditorApplication.Exit(1);
        }

        static void Run(string name, Func<string> check)
        {
            try
            {
                Debug.Log($"AGES-PASS {name} ({check()})");
            }
            catch (Exception e)
            {
                s_Failures++;
                Debug.Log($"AGES-FAIL {name}: {e.Message}\n{e.StackTrace}");
            }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static string Bindings()
        {
            int count = 0;
            foreach (var (name, type, size) in AgesVtH.Structs)
            {
                if (size == 0) continue;
                int actual = UnsafeUtility.SizeOf(type);
                Require(actual == size, $"{name} is {actual} bytes in C#, {size} in the header");
                count++;
            }
            Require(VtSystem.TryGetBackend(out _), "ages_vt did not load: " + VtSystem.Error);
            return $"{count} structs, library loaded";
        }

        // A new texture renders and locks its coarsest page and writes its whole table.
        static string FirstUpdate()
        {
            Require(VtSystem.TryGetBackend(out var b), VtSystem.Error);
            AgesVt vt;
            AgesCore.Check(b.api.create(b.ctx, &vt), "create");
            var pages = new NativeArray<AgesVtPage>(16, Allocator.Temp);
            var writes = new NativeArray<AgesVtTableWrite>(4096, Allocator.Temp);
            var ranges = new NativeArray<AgesVtTableRange>(256, Allocator.Temp);
            var constants = new NativeArray<AgesVtGpuTexture>(16, Allocator.Temp);
            try
            {
                var settings = new AgesVtRvtSettings
                {
                    size = (uint)sizeof(AgesVtRvtSettings),
                    version = AgesVtH.AGES_VT_RVT_SETTINGS_VERSION,
                    material_type = AgesVtH.AGES_VT_MATERIAL_BASE_COLOR,
                    size_in_pages = 16,
                    tile_size = 128,
                    tile_border = 4,
                    pool_width_in_pages = 8,
                };
                var volume = new AgesVtVolume
                {
                    axis_u = new AgesVec3 { x = 1 },
                    axis_v = new AgesVec3 { z = 1 },
                    axis_up = new AgesVec3 { y = 1 },
                    size_u = 100,
                    size_v = 100,
                    size_up = 10,
                };
                AgesVtPoolDesc poolDesc;
                AgesVtTextureDesc desc;
                AgesCore.Check(b.api.describe_rvt(b.ctx, &settings, &volume, &poolDesc, &desc), "describe_rvt");
                AgesVtPool pool;
                AgesCore.Check(b.api.pool_create(b.ctx, vt, &poolDesc, &pool), "pool_create");
                desc.pool = pool;
                AgesVtTexture texture;
                AgesCore.Check(b.api.texture_create(b.ctx, vt, &desc, &texture), "texture_create");
                var input = new AgesVtFrameInput { size = (uint)sizeof(AgesVtFrameInput), version = AgesVtH.AGES_VT_FRAME_INPUT_VERSION, frame = 1 };
                var output = new AgesVtFrameOutput
                {
                    size = (uint)sizeof(AgesVtFrameOutput),
                    version = AgesVtH.AGES_VT_FRAME_OUTPUT_VERSION,
                    pages = (AgesVtPage*)pages.GetUnsafePtr(),
                    writes = (AgesVtTableWrite*)writes.GetUnsafePtr(),
                    ranges = (AgesVtTableRange*)ranges.GetUnsafePtr(),
                    constants = (AgesVtGpuTexture*)constants.GetUnsafePtr(),
                    page_capacity = 16,
                    write_capacity = 4096,
                    range_capacity = 256,
                    constant_capacity = 16,
                };
                AgesCore.Check(b.api.update(b.ctx, vt, &input, &output), "update");
                Require(output.page_count == 1, $"{output.page_count} pages, expected the one root page");
                Require((pages[0].flags & AgesVtH.AGES_VT_PAGE_LOCKED) != 0, "the root page is not locked");
                Require(output.range_count == 5, $"{output.range_count} table ranges, expected one per mip (5)");
                var first = constants[0];   // a fixed buffer needs a variable, not an indexer result
                Require(first.bias[3] == 1f, "the texture is not marked safe to sample");
                return $"{output.write_count} table writes";
            }
            finally
            {
                AgesCore.Check(b.api.destroy(b.ctx, vt), "destroy");
                pages.Dispose();
                writes.Dispose();
                ranges.Dispose();
                constants.Dispose();
            }
        }
    }
}
