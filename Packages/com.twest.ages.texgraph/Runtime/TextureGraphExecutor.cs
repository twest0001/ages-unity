// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace Ages.Texgraph
{
    /// <summary>
    /// Runs the plans of ages_texgraph on the GPU. One per process, because the library's texture pool is
    /// per context: the textures here mirror its resource ids. Main thread only.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class TextureGraphExecutor : IDisposable
    {
        public static TextureGraphExecutor Shared => s_Shared ?? (s_Shared = new TextureGraphExecutor());
        static TextureGraphExecutor s_Shared;

        /// <summary>Finds a kernel's ComputeShader by name ("tg_blend"). Set by the editor.</summary>
        public static Func<string, ComputeShader> ResolveKernel;
        /// <summary>Kernels registered by loaded assets, for player builds.</summary>
        public static readonly Dictionary<string, ComputeShader> RegisteredKernels = new Dictionary<string, ComputeShader>();
        /// <summary>The textures behind image ids (image_register).</summary>
        public readonly Dictionary<ulong, Texture> Images = new Dictionary<ulong, Texture>();
        /// <summary>The materials behind host ids (material nodes).</summary>
        public readonly Dictionary<ulong, Material> Materials = new Dictionary<ulong, Material>();

        readonly Dictionary<uint, RenderTexture> _pool = new Dictionary<uint, RenderTexture>();
        readonly Dictionary<uint, ComputeShader> _kernels = new Dictionary<uint, ComputeShader>();
        readonly Dictionary<uint, string> _kernelNames = new Dictionary<uint, string>();
        GraphicsBuffer _constants;
        NativeArray<AgesTgConstants> _constantsData;
        Texture2D _black;

        ulong _serial;
        uint _generation;                // of the library that made the open plan
        AgesTgPass[] _passes;
        int _next;
        byte* _data;
        Action<List<TextureGraphResult>> _done;

        /// <summary>The numbers of the last plan, for the debugger window.</summary>
        public AgesTgPlanInfo LastPlan { get; private set; }

        public bool Busy
        {
            get
            {
                // A hot swap drops the open plan: its serial and data pointer belong to the old image.
                if (_serial != 0 && TextureGraphSystem.Handle.Generation != _generation)
                {
                    _serial = 0;
                    _done = null;
                }
                return _serial != 0;
            }
        }

        TextureGraphExecutor()
        {
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Dispose;
            UnityEditor.EditorApplication.quitting += Dispose;
#endif
            Application.quitting += Dispose;
        }

        /// <summary>
        /// Plans `instance` and keeps the plan open. Returns false while another plan is running.
        /// `done` receives copies the caller owns (and must release).
        /// </summary>
        public bool Begin(AgesTgInstance instance, Action<List<TextureGraphResult>> done, ulong outputMask = 0,
                          ulong[] previewNodes = null, int maxLog2 = 0, bool force = false)
        {
            if (Busy) return false;
            var handle = TextureGraphSystem.Open();
            ref var api = ref handle.Api;
            var info = new AgesTgPlanInfo { size = (uint)sizeof(AgesTgPlanInfo), version = AgesTexgraphH.AGES_TG_PLAN_INFO_VERSION };
            int previews = previewNodes?.Length ?? 0;
            fixed (ulong* nodes = previewNodes)
            {
                var request = new AgesTgPlanRequest
                {
                    size = (uint)sizeof(AgesTgPlanRequest), version = AgesTexgraphH.AGES_TG_PLAN_REQUEST_VERSION,
                    flags = force ? AgesTexgraphH.AGES_TG_PLAN_FORCE : 0u, preview_count = (uint)previews,
                    output_mask = outputMask, preview_nodes = nodes, max_log2 = maxLog2,
                };
                TextureGraphSystem.Check(api.plan_begin(handle.Context, instance, &request, &info), "texgraph plan_begin");
            }
            LastPlan = info;
            _serial = info.serial;
            _generation = handle.Generation;
            _done = done;
            _next = 0;
            try
            {
                var ops = new AgesTgResourceOp[info.resource_op_count];
                fixed (AgesTgResourceOp* o = ops)
                    if (ops.Length > 0) TextureGraphSystem.Check(api.plan_resource_ops(handle.Context, _serial, 0, (uint)ops.Length, o), "texgraph resource ops");
                // Resource ops are applied before any pass, even if the plan is later cancelled.
                foreach (var op in ops) Apply(op);
                _passes = new AgesTgPass[info.pass_count];
                fixed (AgesTgPass* p = _passes)
                    if (_passes.Length > 0) TextureGraphSystem.Check(api.plan_passes(handle.Context, _serial, 0, (uint)_passes.Length, p), "texgraph passes");
                void* data = null;
                ulong size = 0;
                TextureGraphSystem.Check(api.plan_data(handle.Context, _serial, &data, &size), "texgraph plan data");
                _data = (byte*)data;
            }
            catch
            {
                Cancel();
                throw;
            }
            return true;
        }

        /// <summary>Runs up to `maxPasses` passes. Returns true when the plan is finished (or none is open).</summary>
        public bool Step(int maxPasses = int.MaxValue)
        {
            if (!Busy) return true;
            var handle = TextureGraphSystem.Handle;
            try
            {
                int end = (int)Math.Min(_passes.Length, (long)_next + maxPasses);
                for (; _next < end; _next++) Run(ref _passes[_next]);
                TextureGraphSystem.Check(handle.Api.plan_commit(handle.Context, _serial, (uint)_next), "texgraph plan_commit");
                if (_next < _passes.Length) return false;
                var results = Collect();
                TextureGraphSystem.Check(handle.Api.plan_end(handle.Context, _serial, 0), "texgraph plan_end");
                _serial = 0;
                var done = _done;
                _done = null;
                done?.Invoke(results);
                return true;
            }
            catch
            {
                Cancel();
                throw;
            }
        }

        public void Cancel()
        {
            if (!Busy) return;
            var handle = TextureGraphSystem.Handle;
            handle.Api.plan_end(handle.Context, _serial, AgesTexgraphH.AGES_TG_END_CANCEL);
            _serial = 0;
            _done = null;
        }

        List<TextureGraphResult> Collect()
        {
            var handle = TextureGraphSystem.Handle;
            var info = new List<TextureGraphResult>();
            // The output count is not kept from plan_begin: read one at a time until the range ends.
            for (uint i = 0; ; i++)
            {
                AgesTgPlanOutput o;
                if (handle.Api.plan_outputs(handle.Context, _serial, i, 1, &o) < 0) break;
                if (!_pool.TryGetValue(o.resource_id, out var source)) continue;
                var copy = new RenderTexture(source.descriptor) { wrapMode = TextureWrapMode.Repeat, name = "AGES texture graph output" };
                copy.Create();
                Graphics.CopyTexture(source, copy);
                info.Add(new TextureGraphResult
                {
                    NodeUid = o.node_uid, OutputIndex = o.output_index == AgesTexgraphH.AGES_TG_NONE ? -1 : (int)o.output_index,
                    NameId = o.name_id, Flags = o.flags, Texture = copy,
                });
            }
            return info;
        }

        void Apply(in AgesTgResourceOp op)
        {
            if (_pool.TryGetValue(op.resource_id, out var old))
            {
                Release(old);
                _pool.Remove(op.resource_id);
            }
            if (op.kind != AgesTexgraphH.AGES_TG_RESOURCE_CREATE) return;
            var rt = new RenderTexture((int)op.width, (int)op.height, 0, Format(op.format))
            {
                enableRandomWrite = true, wrapMode = TextureWrapMode.Repeat, useMipMap = false, name = "AGES texture graph " + op.resource_id,
            };
            rt.Create();
            _pool.Add(op.resource_id, rt);
        }

        public static GraphicsFormat Format(int format)
        {
            switch (format)
            {
                case AgesTexgraphH.AGES_TG_FORMAT_R8: return GraphicsFormat.R8_UNorm;
                case AgesTexgraphH.AGES_TG_FORMAT_RG8: return GraphicsFormat.R8G8_UNorm;
                case AgesTexgraphH.AGES_TG_FORMAT_RGBA8: return GraphicsFormat.R8G8B8A8_UNorm;
                case AgesTexgraphH.AGES_TG_FORMAT_R16F: return GraphicsFormat.R16_SFloat;
                case AgesTexgraphH.AGES_TG_FORMAT_RG16F: return GraphicsFormat.R16G16_SFloat;
                case AgesTexgraphH.AGES_TG_FORMAT_R32F: return GraphicsFormat.R32_SFloat;
                case AgesTexgraphH.AGES_TG_FORMAT_RGBA32F: return GraphicsFormat.R32G32B32A32_SFloat;
                default: return GraphicsFormat.R16G16B16A16_SFloat;
            }
        }

        Texture Input(ref AgesTgPass pass, int k)
        {
            uint id = k < pass.input_count ? pass.inputs[k] : AgesTexgraphH.AGES_TG_NONE;
            if (id != AgesTexgraphH.AGES_TG_NONE && _pool.TryGetValue(id, out var rt)) return rt;
            if (_black == null) _black = new Texture2D(1, 1, TextureFormat.RGBA32, false, true) { hideFlags = HideFlags.HideAndDontSave };
            return _black;
        }

        ComputeShader Kernel(uint kernelId, string name = null)
        {
            if (_kernels.TryGetValue(kernelId, out var shader) && shader != null) return shader;
            if (name == null && _kernelNames.Count == 0)
            {
                foreach (var op in TextureGraphCatalogue.Load().Values)
                    if (op.Kernel.Length > 0) _kernelNames[AgesCore.NameId(op.Kernel)] = op.Kernel;
                // Output resampling is a KERNEL pass of the import kernel, which belongs to no op.
                _kernelNames[AgesCore.NameId("tg_import")] = "tg_import";
            }
            if (name == null && !_kernelNames.TryGetValue(kernelId, out name))
                throw new InvalidOperationException($"texture graph: unknown kernel id {kernelId:x8}");
            shader = ResolveKernel?.Invoke(name);
            if (shader == null) RegisteredKernels.TryGetValue(name, out shader);
            if (shader == null) throw new InvalidOperationException("texture graph: no compute shader for " + name);
            _kernels[kernelId] = shader;
            return shader;
        }

        void Upload(in AgesTgConstants constants)
        {
            if (_constants == null)
            {
                _constants = new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, sizeof(AgesTgConstants));
                _constantsData = new NativeArray<AgesTgConstants>(1, Allocator.Persistent);
            }
            _constantsData[0] = constants;
            _constants.SetData(_constantsData);
        }

        void SetConstants(ComputeShader shader, in AgesTgConstants constants)
        {
            Upload(constants);
            shader.SetConstantBuffer("AgesTg", _constants, 0, sizeof(AgesTgConstants));
        }

        /// <summary>The constants of an IMPORT or UPLOAD pass, which the executor fills.</summary>
        static AgesTgConstants PlainConstants(in AgesTgPass pass)
        {
            var c = new AgesTgConstants();
            c.size[0] = pass.width; c.size[1] = pass.height; c.size[2] = 1f / pass.width; c.size[3] = 1f / pass.height;
            c.tile[0] = pass.tile_x; c.tile[1] = pass.tile_y; c.tile[2] = pass.tile_width; c.tile[3] = pass.tile_height;
            return c;
        }

        void Dispatch(ComputeShader shader, ref AgesTgPass pass, Texture input0)
        {
            const string Main = "CSMain";
            int kernel = shader.FindKernel(Main);
            for (int k = 0; k < 8; k++)
                shader.SetTexture(kernel, "_TgIn" + k, k == 0 && input0 != null ? input0 : Input(ref pass, k));
            shader.SetTexture(kernel, "_TgOut", _pool[pass.output]);
            shader.Dispatch(kernel, (int)(pass.tile_width + 7) / 8, (int)(pass.tile_height + 7) / 8, 1);
        }

        void Run(ref AgesTgPass pass)
        {
            byte* data = _data + pass.data_offset;
            switch (pass.kind)
            {
                case AgesTexgraphH.AGES_TG_PASS_KERNEL:
                {
                    var shader = Kernel(pass.kernel_id);
                    SetConstants(shader, *(AgesTgConstants*)data);
                    Dispatch(shader, ref pass, null);
                    break;
                }
                case AgesTexgraphH.AGES_TG_PASS_UPLOAD:
                {
                    var staging = new Texture2D((int)pass.width, (int)pass.height, TextureFormat.RGBAFloat, false, true)
                        { wrapMode = TextureWrapMode.Clamp, hideFlags = HideFlags.HideAndDontSave };
                    var texels = staging.GetRawTextureData<byte>();
                    UnsafeUtility.MemCpy(texels.GetUnsafePtr(), data, Math.Min((long)pass.data_size, texels.Length));
                    staging.Apply(false);
                    var shader = Kernel(AgesCore.NameId("tg_upload"), "tg_upload");
                    SetConstants(shader, PlainConstants(pass));
                    Dispatch(shader, ref pass, staging);
                    Destroy(staging);
                    break;
                }
                case AgesTexgraphH.AGES_TG_PASS_IMPORT:
                {
                    var import = (AgesTgImportData*)data;
                    if (!Images.TryGetValue(import->image_id, out var source))
                        throw new InvalidOperationException($"texture graph: image {import->image_id} has no texture");
                    var shader = Kernel(AgesCore.NameId("tg_import"), "tg_import");
                    SetConstants(shader, PlainConstants(pass));
                    Dispatch(shader, ref pass, source);
                    break;
                }
                case AgesTexgraphH.AGES_TG_PASS_HOST:
                {
                    var host = (AgesTgHostData*)data;
                    if (!Materials.TryGetValue(host->host_id, out var material))
                        throw new InvalidOperationException($"texture graph: material {host->host_id} is not set");
                    Upload(host->constants);
                    material.SetConstantBuffer("AgesTg", _constants, 0, sizeof(AgesTgConstants));
                    material.SetTexture("_TgIn0", Input(ref pass, 0));
                    material.SetTexture("_TgIn1", Input(ref pass, 1));
                    var previous = RenderTexture.active;
                    Graphics.Blit(Texture2D.whiteTexture, _pool[pass.output], material);
                    RenderTexture.active = previous;
                    break;
                }
                default:
                    throw new InvalidOperationException("texture graph: unknown pass kind " + pass.kind);
            }
        }

        static void Destroy(UnityEngine.Object o)
        {
            if (o == null) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(o);
            else UnityEngine.Object.DestroyImmediate(o);
        }

        static void Release(RenderTexture rt)
        {
            if (rt == null) return;
            rt.Release();
            Destroy(rt);
        }

        /// <summary>Drops every pooled texture, here and in the library.</summary>
        public void Dispose()
        {
            Cancel();
            var handle = TextureGraphSystem.Handle;
            if (handle.IsAttached) handle.Api.cache_invalidate(handle.Context);
            foreach (var rt in _pool.Values) Release(rt);
            _pool.Clear();
            _constants?.Release();
            _constants = null;
            if (_constantsData.IsCreated) _constantsData.Dispose();
            Destroy(_black);
            _black = null;
        }
    }

    /// <summary>One result of a plan. The caller owns `Texture`.</summary>
    public struct TextureGraphResult
    {
        public ulong NodeUid;
        public int OutputIndex; // -1: a preview node
        public uint NameId, Flags;
        public RenderTexture Texture;
    }
}
