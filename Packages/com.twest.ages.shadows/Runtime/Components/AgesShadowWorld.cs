// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One per domain: the native context's settings, lights, per-camera views,
// casters, the page pipeline and the caster backends.
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Shadows
{
    /// <summary>One frame's numbers for the debugger window.</summary>
    public struct AgesShadowFrameSample
    {
        public uint Frame;
        public uint Requested, StaticCached, DynamicCached, Invalidated, Empty, Allocated;
        public int FreePages;
        public float Bias;
        public uint Overflow;
        /// <summary>The camera whose render this feedback is from; null if unknown or destroyed.</summary>
        public Camera Camera;
    }

    /// <summary>What the last shadow render of one camera did.</summary>
    public struct AgesShadowCameraFrame
    {
        public uint Frame;
        public int Width, Height, VsmId, ShadowMaps, RasterViews, PreItems, PostItems, LocalLights;
        public bool Projected;
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // native objects outlive Play sessions
    public sealed unsafe class AgesShadowWorld : IDisposable
    {
        static AgesShadowWorld s_World;

        /// <summary>The live world, or null before the first VSM camera.</summary>
        public static AgesShadowWorld Active => s_World;

        /// <summary>Tests replace the caster backends (null: those of the loaded assemblies).</summary>
        public static Func<IAgesVsmCasterBackend[]> BackendFactory;

        public static AgesShadowWorld GetOrCreate()
        {
            if (s_World != null) return s_World;
            try { s_World = new AgesShadowWorld(); }
            catch (Exception e)
            {
                if (!s_LoggedFailure) Debug.LogError($"[ages] virtual shadow maps are off, URP shadows stay: {e.Message}");
                s_LoggedFailure = true;
                return null;
            }
            return s_World;
        }

        static bool s_LoggedFailure;

        /// <summary>Destroys the lights, views and casters; the next camera starts over.</summary>
        public static void Shutdown()
        {
            s_World?.Dispose();
            s_World = null;
            s_LoggedFailure = false;
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void HookReload()
        {
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Shutdown;
            UnityEditor.EditorApplication.quitting += Shutdown;
        }
#endif

        sealed class LightState
        {
            public AgesVsmLight Handle;
            public AgesVsmLightDesc Desc;
            public int InvalidateSeen;
        }

        sealed class ViewState
        {
            public AgesVsmView Handle;
            public ulong LastUsed;
        }

        public readonly SystemHandle<AgesVsmApi> Handle;
        public readonly AgesShadowCasterRegistry Registry;
        public readonly AgesShadowFrameDriver Driver;
        public IAgesVsmPagePipeline Pipeline { get; private set; }
        public IAgesVsmCasterBackend[] Backends { get; private set; }

        readonly Dictionary<AgesShadowLight, LightState> _lights = new Dictionary<AgesShadowLight, LightState>();
        readonly Dictionary<Camera, ViewState> _views = new Dictionary<Camera, ViewState>();
        readonly List<Camera> _deadCameras = new List<Camera>();
        readonly List<AgesShadowLight> _deadLights = new List<AgesShadowLight>();
        byte[] _appliedConfig;
        ulong _renders;

        /// <summary>Feedback history, oldest first.</summary>
        public readonly Queue<AgesShadowFrameSample> History = new Queue<AgesShadowFrameSample>();
        public const int HistoryLength = 240;

        /// <summary>Force every light to render uncached (debugger toggle).</summary>
        public bool CachingDisabled { get; set; }

        AgesShadowWorld()
        {
            Handle = Vsm.Open();
            Registry = new AgesShadowCasterRegistry();
            Driver = new AgesShadowFrameDriver(this);
            Pipeline = AgesVsmPipelines.CreatePagePipeline();
            if (Pipeline != null && !Pipeline.IsSupported)
            {
                Debug.LogWarning("[ages] this GPU can't run the virtual shadow map kernels; URP shadows stay");
                Pipeline.Dispose();
                Pipeline = null;
            }
            var backends = BackendFactory != null ? BackendFactory() : AgesVsmBackends.CreateCasterBackends();
            var supported = new List<IAgesVsmCasterBackend>();
            foreach (var b in backends)
                if (b.IsSupported) supported.Add(b);
                else b.Dispose();
            Backends = supported.ToArray();
            // A new world has a new pool: nothing cached is valid any more.
            AgesCore.Check(Handle.Api.invalidate_all(Handle.Context), "invalidate_all");
        }

        public void Dispose()
        {
            if (Handle.IsAttached)
            {
                Handle.Complete();
                Registry.RemoveAll();
                foreach (var l in _lights.Values) Handle.Api.light_destroy(Handle.Context, l.Handle);
                foreach (var v in _views.Values) Handle.Api.view_destroy(Handle.Context, v.Handle);
                Handle.Api.invalidate_all(Handle.Context);
            }
            _lights.Clear();
            _views.Clear();
            foreach (var b in Backends) b.Dispose();
            Backends = Array.Empty<IAgesVsmCasterBackend>();
            Pipeline?.Dispose();
            Pipeline = null;
            Driver.Dispose();
            Registry.Dispose();
        }

        // ---- config ------------------------------------------------------

        /// <summary>Sends the settings to the library when they changed. Call only between frames.</summary>
        public void ApplyConfig(AgesShadowSettings settings)
        {
            var c = new AgesVsmConfig { size = (uint)sizeof(AgesVsmConfig), version = AgesVsmH.AGES_VSM_CONFIG_VERSION };
            AgesCore.Check(Handle.Api.config_defaults(Handle.Context, &c), "config_defaults");
            c.max_texture_dim = (uint)Mathf.Clamp(Mathf.ClosestPowerOfTwo(SystemInfo.maxTextureSize), 2048, 16384);
            if (settings != null) settings.Apply(ref c);
            var bytes = new byte[sizeof(AgesVsmConfig)];
            Marshal.Copy((IntPtr)(&c), bytes, 0, bytes.Length);
            if (_appliedConfig != null && ((ReadOnlySpan<byte>)bytes).SequenceEqual(_appliedConfig)) return;
            int r = Handle.Api.set_config(Handle.Context, &c);
            if (r < 0) Debug.LogWarning($"[ages] vsm rejected the settings: {AgesCore.ResultName(r)}");
            _appliedConfig = bytes; // don't retry every frame
        }

        // ---- lights and views --------------------------------------------

        /// <summary>The native light of a component, created or updated as needed.</summary>
        public AgesVsmLight SyncLight(AgesShadowLight light)
        {
            PruneLights();
            var d = new AgesVsmLightDesc
            {
                size = (uint)sizeof(AgesVsmLightDesc),
                version = AgesVsmH.AGES_VSM_LIGHT_DESC_VERSION,
                type = AgesVsmH.AGES_VSM_LIGHT_DIRECTIONAL,
                source_radius = Mathf.Tan(0.5f * light.sunAngle * Mathf.Deg2Rad),
                resolution_lod_bias = light.resolutionBias,
                texel_dither_scale = light.ditherScale,
                lighting_channel_mask = 0xFFFFFFFFu,
            };
            Vector3 dir = light.transform.forward;
            d.direction[0] = dir.x; d.direction[1] = dir.y; d.direction[2] = dir.z;
            if (light.IsLocal)
            {
                var l = light.Light;
                d.type = l.type == LightType.Point ? AgesVsmH.AGES_VSM_LIGHT_POINT : AgesVsmH.AGES_VSM_LIGHT_SPOT;
                Vector3 at = light.transform.position;
                d.position[0] = at.x; d.position[1] = at.y; d.position[2] = at.z;
                d.radius = l.range;
                if (l.type == LightType.Spot) d.outer_cone_angle = 0.5f * l.spotAngle * Mathf.Deg2Rad;
                d.source_radius = light.sourceRadius;
            }
            if (light.neverCache) d.flags |= AgesVsmH.AGES_VSM_LIGHT_FORCE_INVALIDATE;

            if (!_lights.TryGetValue(light, out var state))
            {
                state = new LightState { Desc = d, InvalidateSeen = light.InvalidateRequests };
                AgesVsmLight handle;
                AgesCore.Check(Handle.Api.light_create(Handle.Context, &d, &handle), "light_create");
                state.Handle = handle;
                _lights.Add(light, state);
                return handle;
            }
            // "Invalidate" renders the light once uncached, then restores the flag.
            if (state.InvalidateSeen != light.InvalidateRequests) d.flags |= AgesVsmH.AGES_VSM_LIGHT_FORCE_INVALIDATE;
            state.InvalidateSeen = light.InvalidateRequests;
            // Update only on change: the library measures light movement from updates.
            var last = state.Desc;
            if (UnsafeUtility.MemCmp(&last, &d, sizeof(AgesVsmLightDesc)) != 0)
            {
                AgesCore.Check(Handle.Api.light_update(Handle.Context, state.Handle, &d), "light_update");
                state.Desc = d;
            }
            return state.Handle;
        }

        void PruneLights()
        {
            foreach (var kv in _lights)
                if (kv.Key == null || !kv.Key.Casts) _deadLights.Add(kv.Key);
            foreach (var key in _deadLights)
            {
                Handle.Api.light_destroy(Handle.Context, _lights[key].Handle);
                _lights.Remove(key);
            }
            _deadLights.Clear();
        }

        /// <summary>The native view of a camera, updated for this render.</summary>
        public AgesVsmView SyncView(Camera camera, int width, int height)
        {
            _renders++;
            PruneViews();
            var d = new AgesVsmViewDesc
            {
                size = (uint)sizeof(AgesVsmViewDesc),
                version = AgesVsmH.AGES_VSM_VIEW_DESC_VERSION,
                viewport_width = width,
                viewport_height = height,
            };
            Vector3 p = camera.transform.position;
            d.origin[0] = p.x; d.origin[1] = p.y; d.origin[2] = p.z;
            Matrix4x4 view = camera.worldToCameraMatrix;
            view.m03 = view.m13 = view.m23 = 0; // rotation only; translation is -origin
            Matrix4x4 proj = camera.projectionMatrix;
            for (int i = 0; i < 16; i++) // Matrix4x4's indexer is column-major
            {
                d.world_to_view_rotation[i] = view[i];
                d.view_to_clip[i] = proj[i];
            }
            if (!_views.TryGetValue(camera, out var state))
            {
                state = new ViewState();
                AgesVsmView handle;
                AgesCore.Check(Handle.Api.view_create(Handle.Context, &d, &handle), "view_create");
                state.Handle = handle;
                _views.Add(camera, state);
            }
            else AgesCore.Check(Handle.Api.view_update(Handle.Context, state.Handle, &d), "view_update");
            state.LastUsed = _renders;
            return state.Handle;
        }

        // Destroyed cameras, and cameras that stopped rendering a long time ago.
        void PruneViews()
        {
            foreach (var kv in _views)
                if (kv.Key == null || _renders - kv.Value.LastUsed > 600) _deadCameras.Add(kv.Key);
            foreach (var key in _deadCameras)
            {
                Handle.Api.view_destroy(Handle.Context, _views[key].Handle);
                _views.Remove(key);
            }
            _deadCameras.Clear();
        }

        // ---- casters ------------------------------------------------------

        int _castersSyncedFrame = -1;
        uint _backendErrors;

        /// <summary>Lets every backend add, move and remove its casters, then sends the batch.</summary>
        public void SyncCasters()
        {
            _castersSyncedFrame = Time.frameCount;
            for (int i = 0; i < Backends.Length; i++)
            {
                try { Backends[i].SyncCasters(Registry); }
                catch (Exception e)
                {
                    if ((_backendErrors & 1u << i) == 0) Debug.LogException(e);
                    _backendErrors |= 1u << i;
                }
            }
            Registry.Flush();
        }

        // ---- tools -------------------------------------------------------

        /// <summary>Forget every cached page on the next frame.</summary>
        public void InvalidateAll()
        {
            Handle.Complete();
            AgesCore.Check(Handle.Api.invalidate_all(Handle.Context), "invalidate_all");
        }

        public AgesVsmStats Stats()
        {
            var s = new AgesVsmStats { size = (uint)sizeof(AgesVsmStats), version = AgesVsmH.AGES_VSM_STATS_VERSION };
            if (Handle.IsAttached) AgesCore.Check(Handle.Api.get_stats(Handle.Context, &s), "get_stats");
            return s;
        }

        internal void Record(in AgesVsmGpuFeedback f)
        {
            var sample = new AgesShadowFrameSample
            {
                Frame = f.frame_number, FreePages = f.free_physical_pages,
                Bias = f.global_resolution_lod_bias, Overflow = f.overflow_flags,
                Camera = Driver.CameraOfFrame(f.frame_number),
            };
            fixed (uint* s = f.stats)
            {
                if (f.stat_count > AgesVsmH.AGES_VSM_STAT_ALLOCATED_NEW)
                {
                    sample.Requested = s[AgesVsmH.AGES_VSM_STAT_REQUESTED_PAGES];
                    sample.StaticCached = s[AgesVsmH.AGES_VSM_STAT_STATIC_CACHED_PAGES];
                    sample.DynamicCached = s[AgesVsmH.AGES_VSM_STAT_DYNAMIC_CACHED_PAGES];
                    sample.Invalidated = s[AgesVsmH.AGES_VSM_STAT_STATIC_INVALIDATED_PAGES] + s[AgesVsmH.AGES_VSM_STAT_DYNAMIC_INVALIDATED_PAGES];
                    sample.Empty = s[AgesVsmH.AGES_VSM_STAT_EMPTY_PAGES];
                    sample.Allocated = s[AgesVsmH.AGES_VSM_STAT_ALLOCATED_NEW];
                }
            }
            History.Enqueue(sample);
            while (History.Count > HistoryLength) History.Dequeue();
        }

        /// <summary>The library's text dump of lights, cache entries and casters.</summary>
        public string DebugDump()
        {
            if (!Handle.IsAttached) return "";
            Handle.Complete();
            var stream = new MemoryStream();
            var pin = GCHandle.Alloc(stream);
            try
            {
                var writer = new AgesWriter
                {
                    user = (void*)GCHandle.ToIntPtr(pin),
                    write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                };
                AgesCore.Check(Handle.Api.debug_dump(Handle.Context, &writer), "debug_dump");
                return Encoding.UTF8.GetString(stream.ToArray());
            }
            finally { pin.Free(); }
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }
    }
}
