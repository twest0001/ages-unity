// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Runtime.InteropServices;
using UnityEngine;

namespace Ages
{
    /// <summary>
    /// Initialises the loader once per process with Unity's conventions, and drains
    /// its log ring. The loader outlives a scripting-domain reload, so a reload
    /// must not initialise it again.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class AgesHost
    {
        const string InitKey = "Ages.LoaderInitialised";
        static bool s_Ready;
        static uint s_NextSeq;

        public static bool IsReady => s_Ready;
        public static bool VerboseLog;

#if UNITY_EDITOR
        /// <summary>True if this editor process already initialised the loader.</summary>
        public static bool WasInitialized => UnityEditor.SessionState.GetBool(InitKey, false);
#endif

        public static string StagingDirectory =>
            Path.GetFullPath(Path.Combine(Application.dataPath, "..", "Library", "AgesStaging"));

        public static void EnsureInitialized()
        {
            if (s_Ready) return;
#if UNITY_EDITOR
            // SessionState survives a domain reload and dies with the editor process,
            // exactly like the loader.
            if (UnityEditor.SessionState.GetBool(InitKey, false))
            {
                HostParallel.Register();
                s_Ready = true;
                return;
            }
#endif
            // Both blocks must live as long as the loader, so they are never freed.
            var space = (AgesSpace*)Marshal.AllocHGlobal(sizeof(AgesSpace));
            *space = new AgesSpace
            {
                size = (uint)sizeof(AgesSpace),
                version = AgesAbiH.AGES_SPACE_VERSION,
                up = new AgesVec3 { y = 1 },
                forward = new AgesVec3 { z = 1 },
                right = new AgesVec3 { x = 1 },
                handedness = AgesAbiH.AGES_HANDED_LEFT,
                meters_per_unit = 1f,
            };
            var host = (AgesHostApi*)Marshal.AllocHGlobal(sizeof(AgesHostApi));
            *host = new AgesHostApi
            {
                size = (uint)sizeof(AgesHostApi),
                version = AgesAbiH.AGES_HOST_API_VERSION,
                space = space, // every callback is left null: loader defaults, then HostParallel
            };
            var config = new AgesLoaderConfig
            {
                size = (uint)sizeof(AgesLoaderConfig),
                version = AgesLoaderH.AGES_LOADER_CONFIG_VERSION,
                host = host,
                log_ring_capacity = 4096,
            };
#if UNITY_EDITOR
            CleanStaging();
            byte[] staging = AgesCore.Utf8(StagingDirectory);
            config.flags = AgesLoaderH.AGES_LOADER_SHADOW_COPY; // players load in place
            fixed (byte* dir = staging)
            {
                config.staging_dir = dir;
                AgesCore.Check(AgesLoaderNative.ages_loader_init(&config), "ages_loader_init");
            }
            UnityEditor.SessionState.SetBool(InitKey, true);
#else
            AgesCore.Check(AgesLoaderNative.ages_loader_init(&config), "ages_loader_init");
#endif
            HostParallel.Register();
            s_Ready = true;
        }

#if UNITY_EDITOR
        static void CleanStaging()
        {
            Directory.CreateDirectory(StagingDirectory);
            foreach (string f in Directory.GetFiles(StagingDirectory))
            {
                try { File.Delete(f); }
                catch (IOException) { } // another editor of this project still has it open
                catch (UnauthorizedAccessException) { }
            }
        }
#endif

        /// <summary>Moves loader and library log records to the Unity console. Main thread.</summary>
        public static void DrainLog()
        {
            if (!s_Ready) return;
            const int Max = 32;
            AgesLogRecord* records = stackalloc AgesLogRecord[Max];
            uint n;
            do
            {
                n = AgesLoaderNative.ages_loader_drain_log(records, Max);
                for (int i = 0; i < n; i++)
                {
                    AgesLogRecord* r = records + i;
                    if (s_NextSeq != 0 && r->seq > s_NextSeq)
                        Debug.LogWarning($"[ages] {r->seq - s_NextSeq} log records were dropped (ring overflow)");
                    s_NextSeq = r->seq + 1;
                    if (r->level == AgesAbiH.AGES_LOG_DEBUG && !VerboseLog) continue;
                    string text = $"[ages:{AgesCore.FromUtf8(r->system, 16)}] {AgesCore.FromUtf8(r->message, 232)}";
                    if (r->level >= AgesAbiH.AGES_LOG_ERROR) Debug.LogError(text);
                    else if (r->level == AgesAbiH.AGES_LOG_WARN) Debug.LogWarning(text);
                    else Debug.Log(text);
                }
            } while (n == Max);
        }
    }
}
