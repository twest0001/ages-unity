// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Materials
{
    /// <summary>
    /// The global parameter buffer (_AgesMatParams): one fixed-size page per bound
    /// instance, uploaded when the library reports the instance dirty.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class MaterialsRuntime
    {
        const int PageF4 = (int)AgesMaterialsH.AGES_MAT_MAX_PARAM_F4;
        const int InitialPages = 64;
        static readonly int s_BufferId = Shader.PropertyToID("_AgesMatParams");

        static GraphicsBuffer s_Buffer;
        static NativeArray<AgesMatF4> s_Page;
        static int s_Pages;
        static readonly Stack<int> s_Free = new Stack<int>();
        static readonly Dictionary<ulong, AgesMaterialBinder> s_Binders = new Dictionary<ulong, AgesMaterialBinder>();
        static bool s_Hooked;

        internal static int Bind(ulong instance, AgesMaterialBinder binder)
        {
            Hook();
            if (s_Free.Count == 0) Grow();
            s_Binders[instance] = binder;
            return s_Free.Pop();
        }

        internal static void Unbind(ulong instance, int page)
        {
            if (s_Binders.Remove(instance) && page >= 0) s_Free.Push(page);
        }

        internal static int BaseOffset(int page) => page * PageF4;

        static void Grow()
        {
            int pages = s_Pages == 0 ? InitialPages : s_Pages * 2;
            var buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, pages * PageF4, sizeof(AgesMatF4));
            s_Buffer?.Dispose();
            s_Buffer = buffer;
            for (int i = pages - 1; i >= s_Pages; --i) s_Free.Push(i);
            s_Pages = pages;
            Shader.SetGlobalBuffer(s_BufferId, s_Buffer);
            UploadAll();
        }

        /// <summary>Uploads every bound instance (new buffer, or a swapped library).</summary>
        public static void UploadAll()
        {
            if (!MaterialsSystem.TryGet(out var api, out var ctx)) return;
            foreach (var binder in s_Binders.Values) Upload(api, ctx, binder);
        }

        internal static void Upload(AgesMaterialsApi api, void* ctx, AgesMaterialBinder binder)
        {
            if (s_Buffer == null || binder.Page < 0) return;
            if (!s_Page.IsCreated) s_Page = new NativeArray<AgesMatF4>(PageF4, Allocator.Persistent);
            uint count;
            int r = api.instance_write_params(ctx, binder.Instance, (AgesMatF4*)s_Page.GetUnsafePtr(), PageF4, &count);
            if (r < 0) return; // never compiled: leave the page as it is
            s_Buffer.SetData(s_Page, 0, BaseOffset(binder.Page), (int)count);
        }

        static void Flush(ScriptableRenderContext context, List<Camera> cameras)
        {
            if (s_Binders.Count == 0 || !MaterialsSystem.TryGet(out var api, out var ctx)) return;
            var dirty = stackalloc AgesMatDirty[64];
            uint count;
            do
            {
                AgesCore.Check(api.take_dirty(ctx, dirty, 64, &count), "take_dirty");
                for (uint i = 0; i < count; ++i)
                {
                    if (!s_Binders.TryGetValue(dirty[i].instance.id, out var binder)) continue;
                    if ((dirty[i].flags & AgesMaterialsH.AGES_MAT_DIRTY_FAILED) != 0)
                        Debug.LogWarning($"[ages:materials] {binder.name}: {AgesCore.ResultName(dirty[i].error)}", binder);
                    if ((dirty[i].flags & AgesMaterialsH.AGES_MAT_DIRTY_PARAMS) != 0) Upload(api, ctx, binder);
                    if ((dirty[i].flags & (AgesMaterialsH.AGES_MAT_DIRTY_TOPOLOGY | AgesMaterialsH.AGES_MAT_DIRTY_TEXTURES)) != 0)
                        binder.RefreshMaterial();
                }
            } while (count == 64);
        }

        static void Hook()
        {
            if (s_Hooked) return;
            s_Hooked = true;
            RenderPipelineManager.beginContextRendering += Flush;
            Application.quitting += Release;
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Release;
#endif
        }

        static void Release()
        {
            s_Buffer?.Dispose();
            s_Buffer = null;
            if (s_Page.IsCreated) s_Page.Dispose();
            s_Pages = 0;
            s_Free.Clear();
            s_Binders.Clear();
            if (!s_Hooked) return;
            s_Hooked = false;
            RenderPipelineManager.beginContextRendering -= Flush;
            Application.quitting -= Release;
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= Release;
#endif
        }
    }
}
