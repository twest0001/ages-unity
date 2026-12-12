// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.Sky
{
    /// <summary>What Burst jobs read to call ages_sky.</summary>
    public static class SkyShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesSkyApi>> Slot = SharedStatic<ApiSlot<AgesSkyApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// One loaded sky library: its function table and context. The renderer and the
    /// components call through this; validators build their own to run the library
    /// with another host space.
    /// </summary>
    public unsafe struct SkyBackend
    {
        public AgesSkyApi api;
        public void* ctx;
        public uint generation;
        /// <summary>SystemHandle.Epoch when this copy was taken; 0 for a backend the loader does not manage.</summary>
        public int epoch;
        /// <summary>False once a hot swap or close replaced the table and context: take a new backend.</summary>
        public bool IsCurrent => epoch != 0 && SkySystem.Handle.IsCurrent(epoch);
        public float metersPerUnit;
        public bool IsValid => ctx != null;
    }

    /// <summary>The "sky" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class SkySystem
    {
        public const string Name = "sky";
        public const string Package = "com.twest.ages.sky";

        static SystemHandle<AgesSkyApi> s_Handle;
        static uint s_CheckedGeneration;
        static bool s_LayoutOk;
        static string s_Error;

        public static SystemHandle<AgesSkyApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesSkyApi>(Name, Package, AgesSkyH.AGES_SKY_API_MAJOR, SkyShared.Slot);
                    s_Handle.Closed += () => s_CheckedGeneration = 0;
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before
        // anything (a queued swap included) touches it. Never opens or initialises.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>Why the library is not usable, or null.</summary>
        public static string Error => s_Error;

        /// <summary>
        /// The loaded library's table and context, for teardown: never opens or
        /// initialises the library and skips the layout check. False when it is not loaded.
        /// </summary>
        public static bool TryGetLoaded(out SkyBackend backend)
        {
            backend = default;
            var handle = Handle;
            if (!handle.TryAttach()) return false;
            backend = new SkyBackend
            {
                api = handle.Api, ctx = handle.Context, generation = handle.Generation, epoch = handle.Epoch,
                metersPerUnit = 1f,
            };
            return true;
        }

        /// <summary>
        /// The library, opened on first use. Returns false (and sets <see cref="Error"/>,
        /// logging it once) when it cannot be loaded or its GPU constant layout differs
        /// from the one these shaders were generated for.
        /// </summary>
        public static bool TryGetBackend(out SkyBackend backend)
        {
            backend = default;
            try
            {
                var handle = Handle;
                handle.Open();
                if (handle.Generation != s_CheckedGeneration)
                {
                    long layout = 0;
                    var desc = handle.Desc;
                    fixed (byte* key = AgesCore.Utf8("gpu_layout"))
                        AgesCore.Check(desc->query(handle.Context, key, &layout), "query(gpu_layout)");
                    s_CheckedGeneration = handle.Generation;
                    s_LayoutOk = layout == sizeof(AgesSkyGpuConstants);
                    s_Error = s_LayoutOk ? null
                        : $"ages_sky uses a {layout}-byte constant block, these shaders were built for {sizeof(AgesSkyGpuConstants)}. Update the package and the library together.";
                    if (!s_LayoutOk) Debug.LogError("[ages:sky] " + s_Error);
                }
                if (!s_LayoutOk) return false;
                backend = new SkyBackend
                {
                    api = handle.Api,
                    ctx = handle.Context,
                    generation = handle.Generation, epoch = handle.Epoch,
                    metersPerUnit = 1f, // AgesHost's space
                };
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:sky] cannot use the sky library: {e.Message}");
                }
                return false;
            }
        }

        // ---- defaults from the library --------------------------------------

        public static bool Defaults(SkyAtmosphereSettings settings)
        {
            if (!TryGetBackend(out var b)) return false;
            var n = new AgesSkyAtmosphere { size = (uint)sizeof(AgesSkyAtmosphere), version = AgesSkyH.AGES_SKY_ATMOSPHERE_VERSION };
            AgesCore.Check(b.api.default_atmosphere(b.ctx, &n), "default_atmosphere");
            NativeMap.FromNative(n, settings);
            // The library's physical values read pale under a tonemapper; a new atmosphere starts a little bluer (see SkyColor).
            SkyColor.ApplyDefaults(settings);
            return true;
        }

        public static bool Defaults(SkyHeightFogSettings settings)
        {
            if (!TryGetBackend(out var b)) return false;
            var n = new AgesSkyHeightFog { size = (uint)sizeof(AgesSkyHeightFog), version = AgesSkyH.AGES_SKY_HEIGHT_FOG_VERSION };
            AgesCore.Check(b.api.default_height_fog(b.ctx, &n), "default_height_fog");
            NativeMap.FromNative(n, settings);
            // The library's default is a landscape fog; a new fog starts gentle (see SkyHaze).
            settings.densityPerM = SkyHaze.HumanScaleDensityPerM;
            return true;
        }

        public static bool Defaults(SkyCloudSettings settings)
        {
            if (!TryGetBackend(out var b)) return false;
            var n = new AgesSkyClouds { size = (uint)sizeof(AgesSkyClouds), version = AgesSkyH.AGES_SKY_CLOUDS_VERSION };
            AgesCore.Check(b.api.default_clouds(b.ctx, &n), "default_clouds");
            NativeMap.FromNative(n, settings);
            return true;
        }

        public static bool Defaults(SkyLightSettings settings)
        {
            if (!TryGetBackend(out var b)) return false;
            var n = new AgesSkyLight();
            AgesCore.Check(b.api.default_light(b.ctx, &n), "default_light");
            NativeMap.FromNative(n, settings);
            return true;
        }

        public static bool Defaults(SkyFogVolumeSettings settings)
        {
            if (!TryGetBackend(out var b)) return false;
            var n = new AgesSkyFogVolumeDesc();
            AgesCore.Check(b.api.default_fog_volume(b.ctx, &n), "default_fog_volume");
            NativeMap.FromNative(n, settings);
            return true;
        }

        public static bool Preset(SkyQualityPreset preset, SkyQualitySettings settings)
        {
            if (!TryGetBackend(out var b)) return false;
            var n = new AgesSkyQuality { size = (uint)sizeof(AgesSkyQuality), version = AgesSkyH.AGES_SKY_QUALITY_VERSION };
            AgesCore.Check(b.api.quality_preset(b.ctx, (int)preset, &n), "quality_preset");
            NativeMap.FromNative(n, settings);
            return true;
        }
    }
}
