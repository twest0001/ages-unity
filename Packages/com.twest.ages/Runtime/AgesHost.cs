// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Runtime.InteropServices;
using UnityEngine;

namespace Ages
{
    /// <summary>
    /// Initialises the loader with Unity's conventions whenever it is not ready, and drains
    /// its log ring. The loader normally outlives a scripting-domain reload, but the editor
    /// can reset it (a plugin reimport), so readiness is asked of the loader itself.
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

        /// <summary>
        /// Makes the loader ready and the parallel_for registered, before anything else uses the loader.
        /// The native loader is the authority on whether it is initialised: the editor can reset it
        /// without this process noticing (a plugin reimport reloads the library, a domain reload
        /// restarts the managed side), so a flag kept here or in SessionState is never trusted.
        /// A failure logs one error with the real reason, and retries are spaced out.
        /// </summary>
        public static void EnsureInitialized()
        {
#if UNITY_EDITOR
            if (s_Ready && ProbeSafe()) return;
#else
            if (s_Ready) return;
#endif
            s_Ready = false;
            long now = System.Diagnostics.Stopwatch.GetTimestamp() / (System.Diagnostics.Stopwatch.Frequency / 1000);
            if (s_FailMessage != null && now < s_RetryAt)
                throw new AgesException(s_FailMessage, AgesAbiH.AGES_ERR_STATE, true);
            try
            {
                InitializeLoader();
                s_FailMessage = null;
                s_Ready = true;
            }
            catch (Exception e)
            {
                string reason = e is AgesException ae ? ae.Message : $"{e.GetType().Name}: {e.Message}";
                s_FailMessage = "the AGES loader is not initialized (" + reason + ")";
                s_RetryAt = now + RetryMs;
                if (s_LoggedFailure != s_FailMessage)
                {
                    s_LoggedFailure = s_FailMessage;
                    Debug.LogError("[ages] " + s_FailMessage + ". No AGES system can start until this is fixed; the next attempt is in a few seconds.");
                }
                throw new AgesException(s_FailMessage, AgesAbiH.AGES_ERR_STATE, true);
            }
        }

        internal static void ResetFailureForTests() { s_FailMessage = null; s_LoggedFailure = null; s_Ready = false; }

        const long RetryMs = 5000;
        static string s_FailMessage, s_LoggedFailure;
        static long s_RetryAt;

        /// <summary>Times ages_loader_init ran in this domain (tests).</summary>
        internal static int InitCount;

        /// <summary>
        /// Asks the native loader if it is initialised without changing it: ages_loader_find answers STATE only
        /// when it is not (and INVALID_ARG for the null name otherwise). The probe runs on every EnsureInitialized,
        /// so it must never touch the registered parallel callbacks.
        /// </summary>
        internal static Func<bool> LoaderReadyProbe = DefaultProbe;
        static bool ProbeSafe() { try { return LoaderReadyProbe(); } catch (Exception) { return false; } }
        static bool DefaultProbe() => AgesLoaderNative.ages_loader_find(null, null) != AgesAbiH.AGES_ERR_STATE;

        static void InitializeLoader()
        {
#if UNITY_EDITOR
            // ages_loader_init is a no-op for the same config on a ready loader, but the staging
            // clean-up is not, so a loader that is already up is only given its callbacks.
            if (LoaderReadyProbe())
            {
                HostParallel.Register();
                UnityEditor.SessionState.SetBool(InitKey, true);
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
            InitCount++;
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
