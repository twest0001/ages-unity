// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Ages.EditorTools;
using Ages.SmartObjects;
using UnityEditor;
using UnityEngine;

namespace Ages.Audiograph.Tests
{
    /// <summary>
    /// The call order of IHotSwapFence inside HotSwap.Swap, with fake participants
    /// on the real sobj library:
    ///   -executeMethod Ages.Audiograph.Tests.ValidateHotSwapFence.Run
    /// Needs gcc on the host for the failing-commit fixture.
    /// </summary>
    public static unsafe class ValidateHotSwapFence
    {
        sealed class Fake : IHotSwapParticipant, IHotSwapFence
        {
            readonly string _id;
            readonly List<string> _log;
            public bool RegisterResult = true;
            public bool FenceResult = true;
            public bool FenceThrows;
            public IntPtr UnfenceContext, UnfenceApi;

            public Fake(string id, List<string> log)
            {
                _id = id;
                _log = log;
            }

            public string SystemName => Sobj.Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                _log.Add(_id + ".register");
                return RegisterResult;
            }

            public void OnSwapped(in AgesSwapReport report) => _log.Add(_id + ".swapped");

            public bool Fence(string system)
            {
                _log.Add(_id + ".fence");
                if (FenceThrows) throw new InvalidOperationException("fake fence failure (expected by the test)");
                return FenceResult;
            }

            public void Unfence(string system, void* ctx, void* api, bool swapped)
            {
                _log.Add($"{_id}.unfence({(swapped ? "new" : "old")})");
                UnfenceContext = (IntPtr)ctx;
                UnfenceApi = (IntPtr)api;
            }
        }

        static int s_Failures;

        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Runs every case and logs AGES-PASS or AGES-FAIL; returns the failure count.</summary>
        public static int Check()
        {
            s_Failures = 0;
            try { Cases(); }
            catch (Exception e) { Fail("exception: " + e); }
            Debug.Log(s_Failures == 0
                ? "AGES-PASS hotswap fence order | success, failed fence, throwing fence, failed re-register, failed commit"
                : $"AGES-FAIL hotswap fence order | {s_Failures} failed");
            return s_Failures;
        }

        static void Fail(string what)
        {
            s_Failures++;
            Debug.Log("AGES-FAIL hotswap fence case | " + what);
        }

        static void Cases()
        {
            SystemHandle handle = Sobj.Open();
            string good = SystemPaths.Resolve(handle);
            string failing = BuildFailingPlugin();

            // Success: fence after the assets, unfence with the new context, then OnSwapped.
            var log = new List<string>();
            var a = new Fake("a", log);
            IntPtr before = (IntPtr)handle.Context;
            var record = Swap(handle.Name, good, a);
            Expect("success", log, "a.register,a.fence,a.unfence(new),a.swapped");
            Check("success swaps", record.Succeeded, record);
            Check("success passes the new context", a.UnfenceContext == (IntPtr)handle.Context && a.UnfenceContext != before, record);
            Check("success passes the new table", a.UnfenceApi != IntPtr.Zero, record);

            // A fence that refuses: the swap aborts, only the fenced participant is unfenced.
            log.Clear();
            var b = new Fake("b", log) { FenceResult = false };
            var c = new Fake("c", log);
            before = (IntPtr)handle.Context;
            uint generation = handle.Generation;
            record = Swap(handle.Name, good, a, b, c);
            Expect("failed fence", log, "a.register,b.register,c.register,a.fence,b.fence,a.unfence(old)");
            Check("failed fence aborts", !record.Succeeded && handle.Generation == generation, record);
            Check("failed fence passes the old context", a.UnfenceContext == before && (IntPtr)handle.Context == before, record);

            // A fence that throws may have half fenced, so it is unfenced too.
            log.Clear();
            b = new Fake("b", log) { FenceThrows = true };
            record = Swap(handle.Name, good, a, b);
            Expect("throwing fence", log, "a.register,b.register,a.fence,b.fence,a.unfence(old),b.unfence(old)");
            Check("throwing fence aborts", !record.Succeeded && handle.Generation == generation, record);

            // Assets that do not register: nothing is fenced at all.
            log.Clear();
            b = new Fake("b", log) { RegisterResult = false };
            record = Swap(handle.Name, good, a, b);
            Expect("failed re-register", log, "a.register,b.register");
            Check("failed re-register aborts", !record.Succeeded && handle.Generation == generation, record);

            // The new image fails state_load inside swap_commit.
            log.Clear();
            record = Swap(handle.Name, failing, a);
            Expect("failed commit", log, "a.register,a.fence,a.unfence(old)");
            Check("failed commit is reported",
                !record.Succeeded && record.Report.stage == AgesLoaderH.AGES_SWAP_STAGE_LOAD_STATE && handle.Generation == generation, record);
            Check("failed commit passes the old context", a.UnfenceContext == before && (IntPtr)handle.Context == before, record);
        }

        static SwapRecord Swap(string system, string path, params Fake[] fakes)
        {
            foreach (var f in fakes) HotSwap.Add(f);
            try { return HotSwap.Swap(system, path); }
            finally
            {
                foreach (var f in fakes) HotSwap.Remove(f);
            }
        }

        static void Expect(string name, List<string> log, string expected)
        {
            string got = string.Join(",", log);
            if (got == expected) Debug.Log($"AGES-INFO fence {name}: {got}");
            else Fail($"{name}: expected {expected}, got {got}");
        }

        static void Check(string name, bool ok, SwapRecord record)
        {
            if (!ok) Fail($"{name}: result {record.Report.result}, stage {record.Report.stage}");
        }

        static string BuildFailingPlugin()
        {
            string root = SystemPaths.ProjectRoot;
            string temp = Path.Combine(root, "Temp");
            Directory.CreateDirectory(temp);
            string output = Path.Combine(temp, "libages_sobj_fence_fails.so");
            string log = BindingLayoutCheck.Run("gcc",
                "-std=c11 -O2 -Wall -Werror -shared -fPIC -fvisibility=hidden -DFAIL_NAME=\\\"sobj\\\" " +
                $"-DFAIL_API_MAJOR={AgesSobjH.AGES_SOBJ_API_MAJOR} -DFAIL_SCHEMA={AgesSobjH.AGES_SOBJ_STATE_SCHEMA} -I native/include " +
                $"\"Assets/AgesSamples/Editor/Fixtures~/fail_plugin.c\" -o \"{output}\"", root, out int code);
            if (code != 0) throw new InvalidOperationException("fixture build failed: " + log);
            return output;
        }
    }
}
