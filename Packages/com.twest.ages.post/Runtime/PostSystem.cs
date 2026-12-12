// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.Post
{
    /// <summary>The "post" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class PostSystem
    {
        public const string Name = "post";
        public const string Package = "com.twest.ages.post";

        class Key { }
        static readonly SharedStatic<ApiSlot<AgesPostApi>> s_Slot = SharedStatic<ApiSlot<AgesPostApi>>.GetOrCreate<Key>();

        static SystemHandle<AgesPostApi> s_Handle;
        static uint s_CheckedGeneration;
        static bool s_LayoutOk;
        static string s_Error;
        static AgesPostSettings s_Defaults;

        /// <summary>Raised when the library closes: every view handle is gone.</summary>
        public static event Action Closed;

        public static SystemHandle<AgesPostApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesPostApi>(Name, Package, AgesPostH.AGES_POST_API_MAJOR, s_Slot);
                    s_Handle.Closed += () =>
                    {
                        s_CheckedGeneration = 0;
                        Closed?.Invoke();
                    };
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

        /// <summary>The function table and context, or false (logged once) when unusable.</summary>
        public static bool TryGet(out AgesPostApi api, out void* ctx)
        {
            api = default;
            ctx = null;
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
                    s_LayoutOk = layout == sizeof(AgesPostGpuConstants);
                    s_Error = s_LayoutOk ? null
                        : $"ages_post uses a {layout}-byte constant block, these shaders were built for {sizeof(AgesPostGpuConstants)}. Update the package and the library together.";
                    if (s_LayoutOk)
                    {
                        var defaults = new AgesPostSettings { size = (uint)sizeof(AgesPostSettings), version = AgesPostH.AGES_POST_SETTINGS_VERSION };
                        AgesCore.Check(handle.Api.default_settings(handle.Context, &defaults), "default_settings");
                        s_Defaults = defaults;
                    }
                    else Debug.LogError("[ages:post] " + s_Error);
                    s_CheckedGeneration = handle.Generation;
                }
                if (!s_LayoutOk) return false;
                api = handle.Api;
                ctx = handle.Context;
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:post] cannot use the post library: {e.Message}");
                }
                return false;
            }
        }

        /// <summary>The library's default settings (opens the library on first use).</summary>
        public static AgesPostSettings Defaults
        {
            get
            {
                TryGet(out _, out _);
                return s_Defaults;
            }
        }
    }
}
