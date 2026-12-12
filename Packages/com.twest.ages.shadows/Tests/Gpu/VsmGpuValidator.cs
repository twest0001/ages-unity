// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Batch-mode validation of the page pipeline on the editor's
// graphics API:
//   Unity -batchmode -projectPath <p> -executeMethod Ages.Shadows.Tests.Gpu.VsmGpuValidator.Run
// Prints AGES-PASS <item> / AGES-FAIL <item>: <why> and exits 1 on any failure.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using Ages.Shadows.Gpu;
using Unity.Collections;
using UnityEditor;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Tests.Gpu
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VsmGpuValidator
    {
        const string PackagePath = "Packages/com.twest.ages.shadows/";

        static int s_Failures;
        static readonly List<string> s_Errors = new List<string>();

        public static void Run() => EditorApplication.Exit(Execute() == 0 ? 0 : 1);

        /// <summary>Every check without exiting (for a combined run); returns the failure count.</summary>
        public static int Execute()
        {
            s_Failures = 0;
            ShaderUtil.allowAsyncCompilation = false;
            Application.logMessageReceived += OnLog;
            try
            {
                Debug.Log("AGES-INFO " + SystemInfo.graphicsDeviceType + " " + SystemInfo.graphicsDeviceName +
                          ", subgroup size " + SystemInfo.computeSubGroupSize);
                Item("constants-echo", ConstantsEcho);
                Item("constants-table", ConstantsTable);
                Item("marking-near", () => Marking(new Vector3(0f, 3f, 0f), sky: false));
                Item("marking-far", () => Marking(new Vector3(150f, 40f, 80f), sky: false));
                Item("marking-coarse", () => Marking(new Vector3(0f, 3f, 0f), sky: true));

                bool waves;
                using (var probe = new VsmRig(8, 8, 1)) waves = probe.Pipeline.Kernels.UseWaves;
                Debug.Log("AGES-INFO wave kernel variants " + (waves ? "supported" : "not supported"));
                foreach (bool useWaves in waves ? new[] { true, false } : new[] { false })
                {
                    string suffix = useWaves ? "" : "-nowave";
                    Item("allocation-and-cache" + suffix, () => Cache(useWaves));
                    Item("lru-eviction" + suffix, () => Lru(useWaves));
                    Item("pool-overflow" + suffix, () => Overflow(useWaves));
                    Item("invalidation-dynamic" + suffix, () => Invalidation(useWaves, forceStatic: false));
                    Item("invalidation-static" + suffix, () => Invalidation(useWaves, forceStatic: true));
                    Item("projection-smrt" + suffix, () => Projection(useWaves, rays: 4, slice: 1));
                    Item("projection-hard" + suffix, () => Projection(useWaves, rays: 0, slice: 1));
                    Item("projection-dynamic-slice" + suffix, () => Projection(useWaves, rays: 0, slice: 0));
                    Item("hzb" + suffix, () => Hzb(useWaves));
                    LocalLights(useWaves, suffix);
                    Item("prefiltered-distant" + suffix, () => VsmPrefilteredCheck.Run(useWaves));
                    Item("prefiltered-distant-masks" + suffix, () => VsmPrefilteredCheck.Run(useWaves, receiverMasks: true));
                    Item("receiver-mask" + suffix, () => VsmReceiverMaskCheck.Run(useWaves));
                }
                Item("render-graph", VsmRenderGraphCheck.Run);
                Item("compile", Compile);       // last, so that variants in use were compiled
            }
            catch (Exception e)
            {
                s_Failures++;
                Debug.Log("AGES-FAIL validator: " + e);
            }
            finally
            {
                Application.logMessageReceived -= OnLog;
            }
            Debug.Log("AGES-SUMMARY failures " + s_Failures);
            return s_Failures;
        }

        static void OnLog(string message, string stack, LogType type)
        {
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) s_Errors.Add(message);
        }

        // A test returns null when it passes, otherwise why it failed. Logged errors fail it too.
        static void Item(string name, Func<string> test)
        {
            s_Errors.Clear();
            string why;
            try
            {
                why = test();
            }
            catch (Exception e)
            {
                why = e.ToString();
            }
            if (why == null && s_Errors.Count > 0) why = s_Errors.Count + " errors logged, first: " + s_Errors[0];
            else if (why != null && s_Errors.Count > 0) why += " (first logged error: " + s_Errors[0] + ")";
            if (why == null)
            {
                Debug.Log("AGES-PASS " + name);
            }
            else
            {
                s_Failures++;
                Debug.Log("AGES-FAIL " + name + ": " + why.Replace('\n', ' '));
            }
        }

        // ---- compilation ------------------------------------------------------------
        static string Compile()
        {
            string[] paths =
            {
                "Runtime/Gpu/Resources/AgesVsmPageMarking.compute",
                "Runtime/Gpu/Resources/AgesVsmPhysicalPages.compute",
                "Runtime/Gpu/Resources/AgesVsmPageTable.compute",
                "Runtime/Gpu/Resources/AgesVsmInvalidation.compute",
                "Runtime/Gpu/Resources/AgesVsmProjection.compute",
                "Runtime/Gpu/Resources/AgesVsmUtility.compute",
                "Runtime/Gpu/Resources/AgesVsmDebug.compute",
                "Shaders/Tests/AgesVsmTestKernels.compute",
            };
            var problems = new List<string>();
            foreach (string path in paths)
            {
                var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(PackagePath + path);
                if (shader == null)
                {
                    problems.Add(path + " did not load");
                    continue;
                }
                foreach (var m in ShaderUtil.GetComputeShaderMessages(shader))
                    if (m.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                        problems.Add(path + ":" + m.line + " " + m.message);
            }
            return problems.Count == 0 ? null : string.Join("; ", problems.Take(5));
        }

        // ---- frame constants --------------------------------------------------------
        static string ConstantsEcho()
        {
            // Every word distinct, so that an accessor reading the wrong one shows.
            using var rig = new VsmRig(8, 8, 1);
            var blob = rig.MakeConstants(1);
            var words = (uint[])blob.Words.Clone();
            for (int i = 0; i < words.Length; i++) words[i] = 1000u + (uint)i;

            var constants = new GraphicsBuffer(GraphicsBuffer.Target.Constant, words.Length, 4);
            var output = rig.Temp(256, 4);
            try
            {
                constants.SetData(words);
                int k = rig.Tests.FindKernel("AgesVsmTestEchoConstants");
                var cmd = new CommandBuffer();
                cmd.SetComputeConstantBufferParam(rig.Tests, AgesVsmShaderIds.Constants, constants, 0, words.Length * 4);
                cmd.SetComputeBufferParam(rig.Tests, k, "_AgesVsmTestOutput", output);
                cmd.DispatchCompute(rig.Tests, k, 1, 1, 1);
                Graphics.ExecuteCommandBuffer(cmd);
                cmd.Release();

                uint[] echoed = VsmRig.Read(output, 256);
                int n = 0;
                foreach (var (name, word, count) in blob.Fields)
                    for (int i = 0; i < count; i++, n++)
                        if (echoed[n] != words[word + i])
                            return name + "[" + i + "] read " + echoed[n] + ", word " + (word + i) + " holds " + words[word + i];
                return null;
            }
            finally
            {
                constants.Release();
            }
        }

        // The offsets the GPU test used are the ones the native library documents and writes.
        static string ConstantsTable()
        {
            string header = Path.Combine(Application.dataPath, "../native/systems/vsm/epic/vsm_gpu_layout.h");
            var table = new Dictionary<string, int>();
            foreach (string line in File.ReadLines(header))
            {
                Match m = Regex.Match(line, @"^//\s+(\d+)\s+(uint|int|float|int2|float4)\s+(\w+)\s*$");
                if (m.Success) table[m.Groups[3].Value] = int.Parse(m.Groups[1].Value);
            }
            using var rig = new VsmRig(8, 8, 1);
            var blob = rig.MakeConstants(1);
            if (table.Count != blob.Fields.Count)
                return "header lists " + table.Count + " members, validator writes " + blob.Fields.Count;
            foreach (var (name, word, _) in blob.Fields)
                if (!table.TryGetValue(name, out int at) || at != word)
                    return name + " written at word " + word + ", header says " + (table.ContainsKey(name) ? at.ToString() : "nothing");
            return null;
        }

        // ---- page marking -----------------------------------------------------------
        static string Marking(Vector3 cameraPosition, bool sky)
        {
            // Levels 4..9; the last two are coarse and keep their centre pages.
            using var rig = new VsmRig(16, 16, 6, coarseFromIndex: 4);
            rig.LookDownFrom(cameraPosition);
            float depth = rig.FillDepthPlane(sky);

            CommandBuffer cmd = rig.BeginFrame(prevValid: false);
            rig.Pipeline.StagePageSetup(cmd, rig.Depth, default, false);
            rig.Pipeline.StagePostRaster(cmd);
            rig.EndFrame(cmd);

            Dictionary<int, uint> expected = ExpectedRequests(rig, depth, sky, out int pixelPages, out int level);
            if (!sky && pixelPages == 0) return "the test view marks nothing";
            uint[] actual = VsmRig.Read(rig.Pipeline.Resources.RequestFlags[rig.Pipeline.CurrentIndex]);
            var wrong = new List<string>();
            for (int i = 0; i < actual.Length; i++)
            {
                expected.TryGetValue(i, out uint want);
                if (actual[i] == want) continue;
                int w = (int)rig.Desc.page_table_width;
                wrong.Add("(" + (i % w) + "," + (i / w) + ") got " + actual[i] + " want " + want);
            }
            Debug.Log("AGES-INFO marking: " + expected.Count + " pages, " + pixelPages + " from pixels, first level index " + level);
            return wrong.Count == 0 ? null : wrong.Count + " texels differ: " + string.Join(", ", wrong.Take(4));
        }

        // The CPU twin of the marking kernels for directional clipmaps without normals.
        static Dictionary<int, uint> ExpectedRequests(VsmRig rig, float depth, bool sky, out int pixelPages, out int firstLevelIndex)
        {
            var expected = new Dictionary<int, uint>();
            for (int i = 0; i < rig.Levels.Length; i++)
            {
                if (!rig.Levels[i].Coarse) continue;
                // The clipmap origin projects to (.5, .5): the four pages around it.
                for (int y = 63; y <= 64; y++)
                    for (int x = 63; x <= 64; x++)
                        expected[rig.TexelIndex(new Vector3Int(x, y, i))] = VsmRig.CoarseFlags;
            }

            var marked = new HashSet<int>();
            firstLevelIndex = -1;
            if (!sky)
            {
                AgesVsmViewData view = rig.View;
                Matrix4x4 toWorld = view.PixelToTranslatedWorld;
                const int stride = 2;
                const float dilation = 0.05f;
                for (int dy = 0; dy * stride < rig.Height; dy++)
                    for (int dx = 0; dx * stride < rig.Width; dx++)
                    {
                        Vector4 h = toWorld * new Vector4(dx * stride + 0.5f, dy * stride + 0.5f, depth, 1f);
                        Vector3 world = new Vector3(h.x, h.y, h.z) / h.w + view.CameraPosition;
                        int level = Mathf.FloorToInt(0.5f * Mathf.Log(world.sqrMagnitude, 2f));
                        int index = Mathf.Max(0, level - rig.Levels[0].Level);
                        if (index >= rig.Levels.Length) continue;
                        if (firstLevelIndex < 0) firstLevelIndex = index;

                        Vector4 uvz = rig.WorldToShadowUv(index) * new Vector4(world.x, world.y, world.z, 1f);
                        if (uvz.x > 1f || uvz.y > 1f || uvz.z > 1f || uvz.x < -1f || uvz.y < -1f || uvz.z < 0f) continue;
                        float vx = uvz.x * 16384f, vy = uvz.y * 16384f;
                        int px = Mathf.Min((int)Mathf.Max(vx, 0f), 16383) >> 7, py = Mathf.Min((int)Mathf.Max(vy, 0f), 16383) >> 7;
                        marked.Add(rig.TexelIndex(new Vector3Int(px, py, index)));

                        // Dilation along one diagonal, which one by the thread within its 8x8 group.
                        int groupIndex = dx % 8 + 8 * (dy % 8);
                        float ox = (groupIndex & 1) != 0 ? dilation : -dilation;
                        float oy = (groupIndex & 2) != 0 ? dilation : -dilation;
                        for (int sign = -1; sign <= 1; sign += 2)
                        {
                            int qx = Mathf.Min((int)Mathf.Max(vx / 128f + sign * ox, 0f), 127);
                            int qy = Mathf.Min((int)Mathf.Max(vy / 128f + sign * oy, 0f), 127);
                            marked.Add(rig.TexelIndex(new Vector3Int(qx, qy, index)));
                        }
                    }
            }
            foreach (int texel in marked) expected[texel] = VsmRig.RequestFlags;
            pixelPages = marked.Count;
            return expected;
        }

        // ---- allocation and cache ---------------------------------------------------
        const uint AnyLodValid = 0x80000000u;
        const uint UncachedBits = 2u | 4u;      // dynamic, static
        const int StatDynamicInvalidated = 4, StatStaticInvalidated = 2, StatAllocatedNew = 15;

        static List<Vector3Int> Block(int x0, int y0, int width, int height, int level = 0)
        {
            var pages = new List<Vector3Int>();
            for (int y = y0; y < y0 + height; y++)
                for (int x = x0; x < x0 + width; x++)
                    pages.Add(new Vector3Int(x, y, level));
            return pages;
        }

        // The physical page of every requested page, or an explanation.
        static string Mapped(VsmRig rig, List<Vector3Int> pages, out Dictionary<Vector3Int, uint> physical)
        {
            uint[] table = rig.PageTable();
            physical = new Dictionary<Vector3Int, uint>();
            var used = new HashSet<uint>();
            foreach (Vector3Int p in pages)
            {
                uint entry = table[rig.TexelIndex(p)];
                if ((entry & AnyLodValid) == 0u || ((entry >> 20) & 0x3Fu) != 0u) return "page " + p + " is not mapped";
                physical[p] = entry & 0xFFFFFu;
                if (!used.Add(entry & 0xFFFFFu)) return "page " + p + " shares a physical page";
            }
            int mapped = table.Count(e => e != 0u);
            return mapped == pages.Count ? null : mapped + " table entries for " + pages.Count + " pages";
        }

        static string Expect(string what, int got, int want) => got == want ? null : what + " " + got + ", expected " + want;

        static string Cache(bool waves)
        {
            using var rig = new VsmRig(16, 16, 1);
            rig.Pipeline.Kernels.UseWaves = waves;
            var pages = Block(60, 60, 8, 8);

            rig.Frame(pages, prevValid: false);
            string why = Mapped(rig, pages, out var first)
                         ?? Expect("frame 1 allocated", (int)rig.Stats()[StatAllocatedNew], 64)
                         ?? Expect("frame 1 free pages", rig.FreePages(), 256 - 64);
            if (why != null) return why;

            rig.Frame(pages, prevValid: true);
            why = Mapped(rig, pages, out var second)
                  ?? Expect("frame 2 allocated", (int)rig.Stats()[StatAllocatedNew], 0)
                  ?? Expect("frame 2 free pages", rig.FreePages(), 256 - 64);
            if (why != null) return why;
            uint[] flags = rig.PageFlags();
            foreach (var p in pages)
            {
                if (second[p] != first[p]) return "page " + p + " moved";
                if ((flags[rig.TexelIndex(p)] & UncachedBits) != 0u) return "page " + p + " is not cached";
            }

            // The map's content panned by three pages: the same requests keep what overlaps.
            rig.Frame(pages, prevValid: true, offsetX: 3);
            why = Mapped(rig, pages, out var third)
                  ?? Expect("after panning, allocated", (int)rig.Stats()[StatAllocatedNew], 3 * 8);
            if (why != null) return why;
            flags = rig.PageFlags();
            foreach (var p in pages)
            {
                bool kept = p.x >= 63;
                if (kept && third[p] != second[new Vector3Int(p.x - 3, p.y, 0)]) return "page " + p + " did not follow the pan";
                bool uncached = (flags[rig.TexelIndex(p)] & UncachedBits) != 0u;
                if (kept == uncached) return "page " + p + (kept ? " lost its cache" : " should be rendered");
            }
            return null;
        }

        static string Lru(bool waves)
        {
            using var rig = new VsmRig(8, 8, 1);
            rig.Pipeline.Kernels.UseWaves = waves;
            var a1 = Block(0, 0, 6, 1);
            var a2 = Block(10, 0, 34, 1);
            var b = Block(0, 1, 20, 1);
            var c = Block(0, 2, 10, 1);

            var frames = new[] { a1, a2, b, c };
            var free = new[] { 58, 30, 44, 54 };
            for (int i = 0; i < frames.Length; i++)
            {
                rig.Frame(frames[i], prevValid: i > 0);
                string why = Expect("frame " + (i + 1) + " free pages", rig.FreePages(), free[i])
                             ?? Mapped(rig, frames[i], out _);
                if (why != null) return why;
            }

            // Metadata: 24 bytes, flags, frame, vsm id, mip, page x, page y.
            uint[] metadata = new uint[64 * 6];
            rig.Pipeline.Resources.PageMetadata.GetData(metadata);
            var held = new HashSet<Vector2Int>();
            for (int i = 0; i < 64; i++)
                if ((metadata[i * 6] & 1u) != 0u)
                    held.Add(new Vector2Int((int)metadata[i * 6 + 4], (int)metadata[i * 6 + 5]));

            // The four never-used pages go first, then the least recently requested: exactly a1.
            var expected = new HashSet<Vector2Int>(a2.Concat(b).Concat(c).Select(p => new Vector2Int(p.x, p.y)));
            if (held.SetEquals(expected)) return null;
            return "pool holds " + held.Count + " pages; missing " + string.Join(" ", expected.Except(held).Take(6)) +
                   "; unexpected " + string.Join(" ", held.Except(expected).Take(8));
        }

        static string Overflow(bool waves)
        {
            using var rig = new VsmRig(8, 8, 1);
            rig.Pipeline.Kernels.UseWaves = waves;
            rig.Frame(Block(0, 0, 80, 1), prevValid: false);
            string why = Expect("free pages", rig.FreePages(), 64 - 80)
                         ?? Expect("mapped pages", rig.PageTable().Count(e => e != 0u), 64);
            if (why != null) return why;
            if (!rig.Pipeline.TryGetFeedback(out AgesVsmGpuFeedback feedback)) return "no feedback was read back";
            if (feedback.free_physical_pages != -16) return "feedback free pages " + feedback.free_physical_pages;
            if ((feedback.overflow_flags & AgesVsmH.AGES_VSM_OVERFLOW_PAGE_POOL) == 0u) return "pool overflow not flagged";
            return rig.Pipeline.TryGetFeedback(out _) ? "feedback delivered twice" : null;
        }

        // ---- invalidation -----------------------------------------------------------
        static string Invalidation(bool waves, bool forceStatic)
        {
            using var rig = new VsmRig(16, 16, 1);      // level 4: a page is 0.5 units across
            rig.Pipeline.Kernels.UseWaves = waves;
            var pages = Block(60, 60, 8, 8);
            rig.Frame(pages, prevValid: false);

            // A box over pages x 62..63, y 61..62 (a quarter page inside the outer edges).
            Func<float, float> world = page => (page / 128f - 0.5f) * 2f * rig.Levels[0].Radius;
            var min = new Vector2(world(62.25f), world(61.25f));
            var max = new Vector2(world(63.75f), world(62.75f));
            var centre = new Vector3((min.x + max.x) * 0.5f, 0f, (min.y + max.y) * 0.5f);
            var extents = new Vector3((max.x - min.x) * 0.5f, 0.1f, (max.y - min.y) * 0.5f);

            var instances = rig.Temp(1, 96);
            instances.SetData(new[]
            {
                AgesVsmGpuInstance.From(Matrix4x4.Translate(centre), new Bounds(Vector3.zero, extents * 2f), 0,
                                        AgesVsmH.AGES_VSM_INSTANCE_VALID | AgesVsmH.AGES_VSM_INSTANCE_CAST_SHADOW),
            });
            var items = new NativeArray<AgesVsmInvalidationItem>(1, Allocator.Temp);
            items[0] = new AgesVsmInvalidationItem
            {
                instance_count = 1,
                payload = ((uint)VsmRig.FirstId << 8) |
                          (forceStatic ? AgesVsmH.AGES_VSM_INVALIDATION_FORCE_STATIC : 0u),
            };

            bool prepared = false;
            rig.Frame(pages, prevValid: true, beforeSetup: cmd =>
            {
                prepared = rig.Pipeline.PrepareInvalidation(0, items);
                if (prepared) rig.Pipeline.StageInvalidate(cmd, 0, instances);
            });
            if (!prepared) return "the pipeline has no cache data to invalidate";

            uint want = forceStatic ? 2u | 4u : 2u;
            uint[] flags = rig.PageFlags();
            var wrong = new List<string>();
            foreach (var p in pages)
            {
                bool under = p.x >= 62 && p.x <= 63 && p.y >= 61 && p.y <= 62;
                uint got = flags[rig.TexelIndex(p)] & UncachedBits;
                if (got != (under ? want : 0u)) wrong.Add(p.x + "," + p.y + " got " + got);
            }
            if (wrong.Count > 0) return wrong.Count + " pages wrong: " + string.Join("; ", wrong.Take(6));
            uint[] stats = rig.Stats();
            return Expect("dynamic pages invalidated", (int)stats[StatDynamicInvalidated], 4)
                   ?? Expect("static pages invalidated", (int)stats[StatStaticInvalidated], forceStatic ? 4 : 0)
                   ?? Expect("allocated", (int)stats[StatAllocatedNew], 0);
        }

        // ---- local lights -------------------------------------------------------------
        static void LocalLights(bool waves, string suffix)
        {
            // The camera sees about one unit each side of the origin.
            var under = new[] { new VsmLocalLightCheck.Plate { XZ = Rect.MinMaxRect(-0.25f, -0.25f, 0.15f, 0.25f), Height = 1f } };
            // From the side the points seen are on two faces: -x beyond x = 0.5 from
            // the light, -y below it. One shadow on each.
            var side = new[]
            {
                new VsmLocalLightCheck.Plate { XZ = Rect.MinMaxRect(0f, -0.3f, 0.4f, 0.3f), Height = 0.5f },
                new VsmLocalLightCheck.Plate { XZ = Rect.MinMaxRect(1.05f, -0.3f, 1.25f, 0.3f), Height = 0.5f },
            };
            foreach (float source in new[] { 0f, 0.02f })
            {
                string name = (source > 0f ? "-smrt" : "-hard") + suffix;
                Item("local-spot" + name, () => VsmLocalLightCheck.Run(waves, point: false, new Vector3(0f, 2f, 0f), source, under));
                Item("local-point" + name, () => VsmLocalLightCheck.Run(waves, point: true, new Vector3(1.5f, 1f, 0f), source, side));
                Item("local-spot-masks" + name,
                     () => VsmLocalLightCheck.Run(waves, point: false, new Vector3(0f, 2f, 0f), source, under, receiverMasks: true));
                Item("local-point-masks" + name,
                     () => VsmLocalLightCheck.Run(waves, point: true, new Vector3(1.5f, 1f, 0f), source, side, receiverMasks: true));
            }
        }

        // ---- per-page HZB -------------------------------------------------------------
        static string Hzb(bool waves)
        {
            using var rig = new VsmRig(16, 16, 1, hzb: true);
            rig.Pipeline.Kernels.UseWaves = waves;
            if (rig.Pipeline.Resources.Hzb == null) return "no HZB was created";
            var pages = Block(60, 60, 4, 4);

            const float depth = 0.75f;
            CommandBuffer cmd = rig.BeginFrame(prevValid: false);
            rig.Pipeline.StageClearPageData(cmd);
            rig.RequestPages(cmd, pages);
            rig.Pipeline.StageResolveRequests(cmd);
            // Page column 60 is covered fully, 61 by half, 62 and 63 not at all.
            rig.WriteStep(cmd, pages, 61.5f / 128f, depth, slice: 1);
            rig.Pipeline.StagePostRaster(cmd);
            rig.EndFrame(cmd);

            uint[] table = rig.PageTable();
            uint[] top = VsmRig.Read(rig.Pipeline.Resources.Hzb, AgesVsmGpuResources.HzbMips - 1);  // a texel per page
            uint[] fine = VsmRig.Read(rig.Pipeline.Resources.Hzb);                                // 64 x 64 per page
            int width = (int)rig.Desc.hzb_width;
            uint written = unchecked((uint)BitConverter.SingleToInt32Bits(depth));
            var wrong = new List<string>();
            foreach (Vector3Int p in pages)
            {
                uint entry = table[rig.TexelIndex(p)];
                int x = (int)(entry & 0x3FFu), y = (int)((entry >> 10) & 0x3FFu);
                uint whole = top[y * (width >> 6) + x];
                uint left = fine[y * 64 * width + x * 64], right = fine[y * 64 * width + x * 64 + 63];
                // The furthest depth (the smallest) of what each texel covers.
                if (whole != (p.x == 60 ? written : 0u) || left != (p.x <= 61 ? written : 0u) ||
                    right != (p.x == 60 ? written : 0u))
                    wrong.Add($"{p.x},{p.y} page 0x{whole:x8} left 0x{left:x8} right 0x{right:x8}");
            }
            return wrong.Count == 0 ? null : wrong.Count + " pages wrong: " + string.Join("; ", wrong.Take(4));
        }

        // ---- debug views ----------------------------------------------------------
        static Dictionary<AgesVsmDebugView, RenderTexture> DebugViews(VsmRig rig, CommandBuffer cmd)
        {
            var views = new Dictionary<AgesVsmDebugView, RenderTexture>();
            foreach (AgesVsmDebugView view in Enum.GetValues(typeof(AgesVsmDebugView)))
            {
                var target = new RenderTexture(rig.Width, rig.Height, 0, GraphicsFormat.R8G8B8A8_UNorm) { enableRandomWrite = true };
                target.Create();
                views.Add(view, target);
                rig.Pipeline.StageDebugView(cmd, VsmRig.FirstId, view, rig.Depth, target);
            }
            return views;
        }

        static string CheckDebugViews(VsmRig rig, Dictionary<AgesVsmDebugView, RenderTexture> views)
        {
            var wrong = new List<string>();
            foreach (var pair in views)
            {
                var request = AsyncGPUReadback.Request(pair.Value, 0);
                request.WaitForCompletion();
                if (request.hasError) return "readback of " + pair.Key + " failed";
                NativeArray<Color32> pixels = request.GetData<Color32>();
                int covered = 0, yellow = 0, blue = 0;
                foreach (Color32 c in pixels)
                {
                    if (c.a == 0) continue;
                    covered++;
                    if (c.r > 200 && c.g > 200 && c.b < 60) yellow++;
                    if (c.r < 60 && c.g < 60 && c.b > 60) blue++;
                }
                // The plane fills the screen; the pool and clipmap pictures only part of it.
                bool ownPicture = pair.Key is AgesVsmDebugView.PhysicalPool or AgesVsmDebugView.ClipmapVirtualSpace;
                if (covered < pixels.Length / (ownPicture ? 8 : 1) * 9 / 10)
                    wrong.Add(pair.Key + " covers " + covered + " of " + pixels.Length);
                else if (pair.Key == AgesVsmDebugView.ShadowFactor && (yellow < pixels.Length / 4 || blue < pixels.Length / 4))
                    wrong.Add("shadow factor: " + yellow + " lit, " + blue + " shadowed");
                pair.Value.Release();
                UnityEngine.Object.DestroyImmediate(pair.Value);
            }
            return wrong.Count == 0 ? null : string.Join("; ", wrong);
        }

        // ---- projection -------------------------------------------------------------
        static string Projection(bool waves, int rays, int slice)
        {
            using var rig = new VsmRig(16, 16, 1);
            rig.Pipeline.Kernels.UseWaves = waves;
            rig.RaysDirectional = rays;
            rig.FillDepthPlane();                       // the receiver: y = 0

            var output = new RenderTexture(rig.Width, rig.Height, 0, GraphicsFormat.R8_UNorm) { enableRandomWrite = true };
            output.Create();
            try
            {
                CommandBuffer cmd = rig.BeginFrame(prevValid: false);
                rig.Pipeline.StagePageSetup(cmd, rig.Depth, default, false);

                // The caster: a half plane just above the receiver, covering x < 0. Low
                // enough that a normal bias of the wrong scale lifts the receiver past it.
                // It goes into the static slice, so the shadow also needs the merge.
                const float casterHeight = 0.2f;
                rig.WriteStep(cmd, Block(56, 56, 16, 16), 0.5f,
                              casterHeight / (2f * rig.Levels[0].HalfDepth) + 0.5f, slice);

                rig.Pipeline.StagePostRaster(cmd);
                rig.Pipeline.StageProjectDirectional(cmd, VsmRig.FirstId, rig.Depth, default, false, output);
                // The debug views read the same frame; one run of this test checks them.
                var views = rays == 0 && slice == 1 ? DebugViews(rig, cmd) : null;
                rig.EndFrame(cmd);

                var request = AsyncGPUReadback.Request(output, 0);
                request.WaitForCompletion();
                if (request.hasError) return "readback failed";
                NativeArray<byte> factor = request.GetData<byte>();

                AgesVsmViewData view = rig.View;
                Matrix4x4 toWorld = view.PixelToTranslatedWorld;
                float d = rig.Depth.GetPixel(0, 0).r;
                int lit = 0, litRight = 0, shadowed = 0, shadowedRight = 0;
                for (int y = 0; y < rig.Height; y++)
                    for (int x = 0; x < rig.Width; x++)
                    {
                        Vector4 h = toWorld * new Vector4(x + 0.5f, y + 0.5f, d, 1f);
                        float worldX = h.x / h.w + view.CameraPosition.x;
                        byte value = factor[y * rig.Width + x];
                        if (worldX > 0.05f) { lit++; if (value > 127) litRight++; }
                        else if (worldX < -0.05f) { shadowed++; if (value <= 127) shadowedRight++; }
                    }
                Debug.Log("AGES-INFO projection rays " + rays + ": lit " + litRight + "/" + lit +
                          ", shadowed " + shadowedRight + "/" + shadowed);
                if (lit == 0 || shadowed == 0) return "the test view does not straddle the step";
                if (litRight < lit * 0.99f) return "lit side " + litRight + " of " + lit;
                if (shadowedRight < shadowed * 0.99f) return "shadow side " + shadowedRight + " of " + shadowed;
                return views == null ? null : CheckDebugViews(rig, views);
            }
            finally
            {
                output.Release();
                UnityEngine.Object.DestroyImmediate(output);
            }
        }
    }
}
