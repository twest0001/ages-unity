// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#if UNITY_EDITOR
#define AGES_HOTSWAP
#endif
using System;
using System.Collections.Generic;
using System.IO;
using UnityEngine;

namespace Ages
{
    /// <summary>Implemented by whoever registers host-owned assets with a system.</summary>
    public unsafe interface IHotSwapParticipant
    {
        string SystemName { get; }

        /// <summary>
        /// Register the same assets under the same ids into the new image, before
        /// state moves across. `api` points at the new function table. Return false
        /// to abort the swap.
        /// </summary>
        bool ReRegisterAssets(void* ctx, void* api);

        /// <summary>After a committed swap: tables are refreshed, GPU mirrors are dirty.</summary>
        void OnSwapped(in AgesSwapReport report);
    }

    /// <summary>
    /// Optional, for a participant whose system is also entered from an audio thread
    /// (AGES AUDIO calls). Implement it on the same object as IHotSwapParticipant.
    /// </summary>
    public unsafe interface IHotSwapFence
    {
        /// <summary>
        /// Stop AUDIO calls into the current image before it is replaced (blocking,
        /// bounded). False aborts the swap, and an implementation that returns false
        /// leaves itself unfenced.
        /// </summary>
        bool Fence(string system);

        /// <summary>
        /// Resume AUDIO calls into `ctx`/`api`: the new image when `swapped`, else the
        /// old one, untouched. Called once for every Fence that returned true or threw.
        /// </summary>
        void Unfence(string system, void* ctx, void* api, bool swapped);
    }

    /// <summary>
    /// Marks a field that keeps a copy of a system's function table (or a struct holding
    /// one) beyond a single call. A hot swap gives the system a new context and unloads
    /// the old image, so such a copy must be refreshed before it is called again: say how
    /// in `how` (for example "IsCurrent checked before every call" or "OnSwapped").
    /// Ages.Tests.HotSwapSafetyTests fails on an unmarked copy.
    /// </summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class RefreshedOnSwapAttribute : Attribute
    {
        public readonly string How;
        public RefreshedOnSwapAttribute(string how) => How = how;
    }

    public sealed class SwapRecord
    {
        public string System;
        public string Path;
        public string BuildId;
        public DateTime Time;
        public AgesSwapReport Report;
        public bool Succeeded => Report.result >= 0;
        /// <summary>Time in the loader (copy, open, init, save, load).</summary>
        public double Milliseconds => Report.elapsed_ns / 1e6;
        /// <summary>The whole stall seen by the host, asset re-registration included.</summary>
        public double HostMilliseconds;
    }

    /// <summary>
    /// The swap sequence of ARCHITECTURE section 3. Compiled out of players: only the
    /// participant registry remains, so runtime code needs no #if.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class HotSwap
    {
        static readonly List<IHotSwapParticipant> s_Participants = new List<IHotSwapParticipant>();

        public static void Add(IHotSwapParticipant p)
        {
            if (!s_Participants.Contains(p)) s_Participants.Add(p);
        }

        public static void Remove(IHotSwapParticipant p) => s_Participants.Remove(p);

#if AGES_HOTSWAP
        static readonly List<SwapRecord> s_History = new List<SwapRecord>();
        static readonly List<(string system, string path)> s_Pending = new List<(string, string)>();
        // Systems whose queued swap is waiting for their work in flight: since when, and whether that was logged.
        static readonly Dictionary<string, (long since, bool logged)> s_Deferred = new Dictionary<string, (long, bool)>();
        const double DeferralLogSeconds = 5;
        // Copies of every image that was successfully loaded, oldest first, for "revert".
        static readonly Dictionary<string, List<string>> s_Images = new Dictionary<string, List<string>>();

        public static IReadOnlyList<SwapRecord> History => s_History;
        public static event Action<SwapRecord> Swapped;

        /// <summary>Queue a swap for the next frame boundary. A later request for the same system replaces it.</summary>
        public static void Request(string system, string path = null)
        {
            int at = s_Pending.FindIndex(p => p.system == system);
            if (at < 0) s_Pending.Add((system, path));
            else s_Pending[at] = (system, path);
        }

        /// <summary>Run queued swaps. Call only at a frame boundary, on the main thread.</summary>
        public static void ProcessPending()
        {
            if (s_Pending.Count == 0) return;
            // Re-attach must come before any swap: a recompile and a new native
            // build can land in the same frame.
            foreach (var h in SystemHandle.All) h.TryAttach();
            var queued = s_Pending.ToArray();
            s_Pending.Clear();
            foreach (var (system, path) in queued)
            {
                var handle = SystemHandle.Find(system);
                if (handle != null && handle.WorkInFlight > 0) Defer(handle, path); // retry next frame
                else Swap(system, path);
            }
        }

        static void Defer(SystemHandle handle, string path)
        {
            Request(handle.Name, path);
            long now = System.Diagnostics.Stopwatch.GetTimestamp();
            if (!s_Deferred.TryGetValue(handle.Name, out var d)) d = (now, false);
            if (!d.logged && now - d.since >= DeferralLogSeconds * System.Diagnostics.Stopwatch.Frequency)
            {
                Debug.Log($"[ages] swap {handle.Name} deferred ({handle.WorkInFlight} ops in flight)");
                d.logged = true;
            }
            s_Deferred[handle.Name] = d;
        }

        /// <summary>
        /// Swap now. The caller guarantees a frame boundary (no call into the library
        /// in flight). While the system has work in flight (SystemHandle.BeginWork)
        /// the swap is queued instead, and this returns null.
        /// </summary>
        public static SwapRecord Swap(string system, string path = null)
        {
            var handle = SystemHandle.Find(system);
            if (handle == null || !handle.TryAttach())
            {
                Debug.LogWarning($"[ages] swap {system}: not loaded");
                return null;
            }
            if (handle.WorkInFlight > 0)
            {
                Defer(handle, path);
                return null;
            }
            s_Deferred.Remove(system);
            path = path ?? SystemPaths.Resolve(handle);
            var clock = System.Diagnostics.Stopwatch.StartNew();
            handle.Complete();

            var report = new AgesSwapReport { size = (uint)sizeof(AgesSwapReport), version = AgesLoaderH.AGES_SWAP_REPORT_VERSION };
            var next = new AgesLoaderBinding { size = (uint)sizeof(AgesLoaderBinding) };
            void* pending = null;
            int r;
            fixed (byte* p = AgesCore.Utf8(path))
                r = AgesLoaderNative.ages_loader_swap_begin(handle.Plugin, p, &pending, &next, &report);

            var participants = s_Participants.FindAll(x => x.SystemName == system);
            var fenced = new List<IHotSwapFence>();
            bool swapped = false;
            try
            {
                if (r >= 0)
                {
                    bool ok = true;
                    foreach (var participant in participants)
                    {
                        try { ok &= participant.ReRegisterAssets(next.ctx, next.api); }
                        catch (Exception e) { Debug.LogException(e); ok = false; }
                    }
                    // Audio keeps playing the old image until here; the old context is
                    // only touched by the commit.
                    foreach (var participant in participants)
                    {
                        if (!ok) break;
                        if (!(participant is IHotSwapFence fence)) continue;
                        try
                        {
                            if (fence.Fence(system)) fenced.Add(fence);
                            else ok = false;
                        }
                        catch (Exception e) { Debug.LogException(e); fenced.Add(fence); ok = false; }
                    }
                    if (ok)
                    {
                        r = AgesLoaderNative.ages_loader_swap_commit(pending, &report);
                        swapped = r >= 0;
                    }
                    else
                    {
                        AgesLoaderNative.ages_loader_swap_abort(pending);
                        report.result = AgesAbiH.AGES_ERR_STATE;
                    }
                }
                if (r < 0 && report.result >= 0) report.result = r;
                handle.Refresh();
            }
            finally { Unfence(handle, fenced, swapped); }

            var record = new SwapRecord
            {
                System = system, Path = path, BuildId = handle.BuildId, Time = DateTime.Now, Report = report,
                HostMilliseconds = clock.Elapsed.TotalMilliseconds,
            };
            s_History.Add(record);
            AgesHost.DrainLog();
            if (record.Succeeded)
            {
                Keep(handle, path);
                foreach (var participant in participants)
                {
                    try { participant.OnSwapped(report); }
                    catch (Exception e) { Debug.LogException(e); }
                }
                Debug.Log($"[ages] swapped {system} to {handle.BuildId} in {record.Milliseconds:F2} ms, state {report.state_bytes} B, " +
                          $"generation {report.generation}, old unloaded {report.old_unloaded}, leaked {report.old_leaked_bytes} B");
            }
            else
            {
                Debug.LogWarning($"[ages] swap {system} failed at stage {report.stage}: {AgesCore.ResultName(report.result)}; " +
                                 "the previous image keeps running");
            }
            Swapped?.Invoke(record);
            return record;
        }

        static void Unfence(SystemHandle handle, List<IHotSwapFence> fenced, bool swapped)
        {
            if (fenced.Count == 0) return;
            // From the loader, not the handle: the new image after a commit, else the old one.
            var binding = new AgesLoaderBinding { size = (uint)sizeof(AgesLoaderBinding) };
            if (AgesLoaderNative.ages_loader_get(handle.Plugin, &binding) < 0) binding = default;
            foreach (var fence in fenced)
            {
                try { fence.Unfence(handle.Name, binding.ctx, binding.api, swapped); }
                catch (Exception e) { Debug.LogException(e); }
            }
        }

        internal static void Remember(SystemHandle handle, string path)
        {
            s_Images.Remove(handle.Name);
            Keep(handle, path);
        }

        static void Keep(SystemHandle handle, string path)
        {
            if (!s_Images.TryGetValue(handle.Name, out var images)) s_Images[handle.Name] = images = new List<string>();
            try
            {
                string dir = System.IO.Path.Combine(AgesHost.StagingDirectory, "history");
                Directory.CreateDirectory(dir);
                string copy = System.IO.Path.Combine(dir, $"{handle.Name}-gen{handle.Generation}{System.IO.Path.GetExtension(path)}");
                if (System.IO.Path.GetFullPath(path) != copy) File.Copy(path, copy, true);
                images.Remove(copy);
                images.Add(copy);
                while (images.Count > 4) images.RemoveAt(0);
            }
            catch (IOException e) { Debug.LogWarning($"[ages] could not keep a copy of {path}: {e.Message}"); }
        }

        public static bool CanRevert(string system) => s_Images.TryGetValue(system, out var l) && l.Count > 1;

        /// <summary>Swap back to the image that was loaded before the current one.</summary>
        public static SwapRecord Revert(string system) =>
            CanRevert(system) ? Swap(system, s_Images[system][s_Images[system].Count - 2]) : null;
#else
        public static void ProcessPending() { }
#endif
    }
}
