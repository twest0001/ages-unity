// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using Ages.Hsm;
using Ages.Hsm.EditorTools;
using Ages.Samples;
using Ages.SmartObjects;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Ages.SmartObjects.EditorTools;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEditor.Build.Reporting;
using UnityEngine;
using UnityEngine.UIElements;
using Debug = UnityEngine.Debug;

namespace Ages.EditorTools
{
    /// <summary>
    /// Acceptance run (batch mode, no -quit):
    ///   -executeMethod Ages.EditorTools.Validation.Run
    /// Needs scripts/build.sh all release --install first. Logs AGES-PASS and
    /// AGES-FAIL lines and exits with 1 if anything failed.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class Validation
    {
        const string StageKey = "Ages.Validation.Stage";
        const string PassKey = "Ages.Validation.Pass";
        const string FailKey = "Ages.Validation.Fail";
        const string ReloadKey = "Ages.Validation.Reload";
        const int Frames = 1000;
        const float Step = 1f / 60f;

        static int s_ReloadMarker; // any static: a domain reload resets it

        [Serializable]
        class ReloadState
        {
            public uint sobjGeneration, hsmGeneration;
            public string sobjHash, hsmHash;
            public ulong world;
            public int instances;
            public string otherSobj;
        }

        static string Root => SystemPaths.ProjectRoot;
        static string Variant(string letter, string system) =>
            Path.Combine(Root, "native/out/validation-" + letter, SystemPaths.FileName(system));

        // ---- reporting -----------------------------------------------------

        static void Report(bool ok, string name, string detail)
        {
            string key = ok ? PassKey : FailKey;
            SessionState.SetInt(key, SessionState.GetInt(key, 0) + 1);
            Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} {name} | {detail}");
        }

        static void Info(string text) => Debug.Log("AGES-INFO " + text);

        static void Section(string name, Action body)
        {
            try { body(); }
            catch (Exception e) { Report(false, name, "exception: " + e); }
            AgesHost.DrainLog();
        }

        static void Quiet()
        {
            Application.SetStackTraceLogType(LogType.Log, StackTraceLogType.None);
            Application.SetStackTraceLogType(LogType.Warning, StackTraceLogType.None);
        }

        // ---- entry points ----------------------------------------------------

        public static void Run()
        {
            Quiet();
            SessionState.SetInt(PassKey, 0);
            SessionState.SetInt(FailKey, 0);
            SessionState.SetString(StageKey, "");
            BurstCompiler.Options.EnableBurstCompileSynchronously = true;
            s_ReloadMarker = 1;

            Section("bindings", Bindings);
            Section("source-scans", SourceScans);
            Section("editor-kit", EditorKit);
            Section("native-plugins", () =>
            {
                NativePluginSettings.Configure();
                foreach (var h in new SystemHandle[] { Sobj.Handle, HsmSystem.Handle })
                    Report(File.Exists(SystemPaths.Packaged(h)), "packaged-library",
                           $"{SystemPaths.Packaged(h)} (scripts/build.sh linux release --install)");
            });
            bool built = false;
            Section("variant-builds", () => built = BuildVariants());
            if (built)
            {
                Section("load", Load);
                Section("village-and-hot-swap", VillageAndHotSwap);
                Section("rollback", Rollback);
                Section("components", Components);
                Section("windows", Windows);
                Section("host-parallel", HostParallelFor);
                Section("swap-deferral", SwapDeferral);
                Section("swap-fence", SwapFence);
                Section("editors", Editors);
                Section("reload", StartReload);
                if (SessionState.GetString(StageKey, "") == "reload") return; // continues in Resume()
                StartPlayMode();
                return;
            }
            Finish();
        }

        static void Finish()
        {
            Section("licence-gate-and-player", LicenceAndPlayer);
            int fails = SessionState.GetInt(FailKey, 0);
            Debug.Log($"AGES-{(fails == 0 ? "PASS" : "FAIL")} summary | {SessionState.GetInt(PassKey, 0)} passed, {fails} failed");
            SessionState.SetString(StageKey, "");
            if (Application.isBatchMode) EditorApplication.Exit(fails == 0 ? 0 : 1);
        }

        [InitializeOnLoadMethod]
        static void Resume()
        {
            // Entering Play Mode reloads scripts too unless the project turns that off.
            if (SessionState.GetString(StageKey, "") == "play") EditorApplication.update += PlayStep;
            if (SessionState.GetString(StageKey, "") != "reload") return;
            EditorApplication.delayCall += () =>
            {
                Quiet();
                SessionState.SetString(StageKey, "after-reload");
                Section("reload", AfterReload);
                StartPlayMode();
            };
        }

        // ---- editor kit: docs/EDITOR-UX.md section 12 -------------------------

        static void EditorKit()
        {
            foreach (string package in new[] { "com.twest.ages", "com.twest.ages.editor", "com.twest.ages.hsm", "com.twest.ages.smartobjects" })
            {
                var issues = Ages.EditorKit.AgesEditorAudit.Run(package);
                var errors = issues.Where(i => i.Severity == Ages.EditorKit.AgesSeverity.Error).Select(i => i.Message).ToList();
                Report(errors.Count == 0, "editor.audit " + package,
                       errors.Count == 0 ? $"{issues.Count} warnings" : string.Join(" / ", errors));
            }
            Report(Ages.EditorKit.AgesWindowCapture.OpenEachWindow(), "editor.windows",
                   "every [AgesCapture] and [AgesTool] window opened, built and closed (details above)");
        }

        // ---- 1, 7: bindings and sources --------------------------------------

        static void Bindings()
        {
            string output = BindingLayoutCheck.Run("python3", "scripts/gen_bindings.py --check", Root, out int code);
            Report(code == 0, "bindings-current", output.Trim().Replace("\n", "; "));
            var r = BindingLayoutCheck.Check();
            Report(r.Problems.Count == 0 && r.Structs > 0, "bindings-layout",
                   $"{r.Headers} headers, {r.Structs} structs, {r.Fields} fields, {r.Constants} constants match gcc" +
                   (r.Problems.Count == 0 ? "" : ": " + string.Join("; ", r.Problems)));
        }

        static void SourceScans()
        {
            var unity = new List<string>();
            foreach (string path in Directory.EnumerateFiles(Path.Combine(Root, "native"), "*", SearchOption.AllDirectories))
            {
                string rel = path.Substring(Root.Length + 1);
                if (rel.StartsWith("native/out/") || rel.StartsWith("native/build")) continue;
                if (File.ReadAllText(path).Contains("UnityEngine")) unity.Add(rel);
            }
            Report(unity.Count == 0, "no-UnityEngine-in-native", unity.Count == 0 ? "grep of native/ found nothing" : string.Join(", ", unity));

            var imports = new List<string>();
            var attribute = new Regex(@"^\s*\[(?:[\w.]+\.)?DllImport\s*\(\s*([^,)]+)", RegexOptions.Multiline);
            var folders = Directory.GetDirectories(Path.Combine(Root, "Packages"), "com.twest.ages*").Append(Path.Combine(Root, "Assets"));
            foreach (string folder in folders)
                foreach (string path in Directory.EnumerateFiles(folder, "*.cs", SearchOption.AllDirectories))
                {
                    // Virtual geometry's samples (Assets/VGSamples) belong to that separate product.
                    if (path.Replace('\\', '/').Contains("/Assets/VGSamples/")) continue;
                    string source = File.ReadAllText(path);
                    // ARCHITECTURE section 5: audiograph's permanent audio plugin, which Unity must load itself.
                    if (path.Replace('\\', '/').Contains("/com.twest.ages.audiograph/") && source.Contains("\"AudioPluginAgesGraph\""))
                        continue;
                    // The sky units check opens the sky library with a host of its own: kernel32 on Windows, libdl elsewhere, chosen at compile time.
                    if (path.Replace('\\', '/').EndsWith("/com.twest.ages.sky/Editor/Validation/CentimetreBackend.cs")) continue;
                    foreach (Match m in attribute.Matches(source))
                        imports.Add($"{path.Substring(Root.Length + 1)}:{m.Groups[1].Value.Trim()}");
                }
            const string loader = "Packages/com.twest.ages/Runtime/Generated/AgesLoader.g.cs:Lib";
            Report(imports.Count > 0 && imports.All(i => i == loader), "only-the-loader-is-DllImported",
                   $"{imports.Count} DllImports in AGES packages and Assets, all in AgesLoader.g.cs to ages_loader" +
                   (imports.All(i => i == loader) ? "" : ": " + string.Join(", ", imports.Where(i => i != loader))) +
                   " (com.twest.virtualgeometry and Assets/VGSamples are a separate product and are not scanned)");
        }

        // ---- library variants -------------------------------------------------

        static bool BuildVariants()
        {
            // Two different images of each library: another build_id and optimisation level.
            string extra = Environment.GetEnvironmentVariable("AGES_VALIDATION_CXXFLAGS") ?? "";
            var script = new StringBuilder("set -e\ncd \"$1\"\n");
            foreach (var (letter, type) in new[] { ("a", "Release"), ("b", "RelWithDebInfo") })
            {
                string dir = "native/build-validation-" + letter;
                script.Append($"cmake -S native -B {dir} -G Ninja -DCMAKE_BUILD_TYPE={type} -DAGES_PRESET_NAME=validation-{letter} " +
                              $"-DAGES_BUILD_TESTS=OFF '-DCMAKE_CXX_FLAGS=-DAGES_BUILD_ID=\\\"variant-{letter}\\\" {extra}' >/dev/null\n");
                script.Append($"nice -n 10 cmake --build {dir} --target ages_sobj ages_hsm\n");
            }
            Directory.CreateDirectory(Path.Combine(Root, "Temp"));
            File.WriteAllText(Path.Combine(Root, "Temp/ages_variants.sh"), script.ToString());
            string log = BindingLayoutCheck.Run("distrobox", $"enter ages-build -- bash \"{Root}/Temp/ages_variants.sh\" \"{Root}\"", Root, out int code);
            bool ok = code == 0 && new[] { "a", "b" }.All(v => File.Exists(Variant(v, "sobj")) && File.Exists(Variant(v, "hsm")));
            Report(ok, "variant-builds", ok ? "native/out/validation-a and -b built in ages-build" : log);
            return ok;
        }

        // ---- 2: load -------------------------------------------------------

        static void Restart(string variant = "a")
        {
            foreach (SystemHandle h in new SystemHandle[] { Sobj.Handle, HsmSystem.Handle })
            {
                if (!h.IsAttached) h.TryAttach();
                if (h.IsAttached) h.Close();
            }
            Sobj.ForgetTemplates();
            HsmSystem.ForgetAssets();
            Sobj.Open(Variant(variant, "sobj"));
            HsmSystem.Open(Variant(variant, "hsm"));
        }

        static void Load()
        {
            Restart();
            string maps = File.Exists("/proc/self/maps") ? File.ReadAllText("/proc/self/maps") : "";
            foreach (SystemHandle h in new SystemHandle[] { Sobj.Handle, HsmSystem.Handle })
            {
                bool shadow = Regex.IsMatch(maps, $@"Library/AgesStaging/{h.Name}-\d+-[0-9a-f]+\.so");
                Report(h.IsAttached && h.BuildId == "variant-a" && shadow, "load-from-shadow-copy",
                       $"{h.Name}: build {h.BuildId}, generation {h.Generation}, shadow copy mapped: {shadow}");
            }
        }

        // ---- 2, 3, 5: village and swaps --------------------------------------

        sealed class RunResult
        {
            public byte[] Sobj, Hsm;
            public long Claims, Lost, Releases, Seats, Commands;
            public List<SwapRecord> Swaps = new List<SwapRecord>();
            public bool BurstQueries, BurstTicks;
            public double Seconds;
            public string Counters => $"claims {Claims}, lost races {Lost}, releases {Releases}, seats taken {Seats}, commands {Commands}";
        }

        static RunResult RunVillage(bool swap)
        {
            Restart();
            var result = new RunResult();
            var clock = Stopwatch.StartNew();
            using (var sim = new VillageSim(VillageSim.Settings.Default))
            {
                string next = "b";
                for (int frame = 0; frame < Frames; frame++)
                {
                    if (swap && frame % 100 == 50)
                    {
                        result.Swaps.Add(HotSwap.Swap("sobj", Variant(next, "sobj")));
                        result.Swaps.Add(HotSwap.Swap("hsm", Variant(next, "hsm")));
                        next = next == "b" ? "a" : "b";
                    }
                    sim.Tick(Step);
                    if (frame % 100 == 0) AgesHost.DrainLog();
                }
                result.Sobj = Ages.SmartObjects.Sobj.Handle.SaveState();
                result.Hsm = HsmSystem.Handle.SaveState();
                result.Claims = sim.Claims;
                result.Lost = sim.FailedClaims;
                result.Releases = sim.Releases;
                result.Seats = sim.SeatsTaken;
                result.Commands = sim.Machines.CommandsDispatched;
                result.BurstQueries = sim.QueriesRanAsBurst;
                result.BurstTicks = sim.Machines.RanAsBurst;
            }
            result.Seconds = clock.Elapsed.TotalSeconds;
            return result;
        }

        static string Hash(byte[] data)
        {
            using (var sha = SHA256.Create())
                return BitConverter.ToString(sha.ComputeHash(data), 0, 8).Replace("-", "").ToLowerInvariant();
        }

        /// <summary>Which chunks of two state blobs (ages_plugin.h) differ.</summary>
        static string Diff(byte[] a, byte[] b)
        {
            var text = new StringBuilder($"{a.Length} vs {b.Length} bytes");
            for (int at = 48; at + 24 <= a.Length && at + 24 <= b.Length;)
            {
                int size = (int)BitConverter.ToUInt64(a, at + 16);
                var differ = Enumerable.Range(at + 24, size).Where(i => i >= b.Length || a[i] != b[i]).ToList();
                if (differ.Count > 0)
                    text.Append($", chunk {Encoding.ASCII.GetString(a, at, 4)}: {differ.Count} bytes differ from offset {differ[0] - at - 24}");
                at += 24 + (size + 7) / 8 * 8;
            }
            return text.ToString();
        }

        static void VillageAndHotSwap()
        {
            var plain = RunVillage(false);
            Report(plain.Claims > 500 && plain.Releases > 500 && plain.Seats > 500, "village-1000-frames-edit-mode",
                   $"1000 agents, 500 benches, {Frames} manual ticks in {plain.Seconds:F1} s: {plain.Counters}");
            var swapped = RunVillage(true);

            var records = swapped.Swaps;
            bool allOk = records.Count == 20 && records.All(r => r != null && r.Succeeded);
            Report(allOk, "swaps-succeed", $"{records.Count(r => r != null && r.Succeeded)}/{records.Count} swaps (10 per library)");
            bool alternate = allOk && records.Select((r, i) => r.BuildId == ((i / 2) % 2 == 0 ? "variant-b" : "variant-a")).All(x => x);
            Report(alternate, "swaps-alternate-builds", "build ids alternate variant-b, variant-a");
            Report(allOk && records.All(r => r.Report.old_unloaded == 1 && r.Report.old_leaked_bytes == 0), "swaps-unload-and-leak-free",
                   $"old_unloaded == 1 in {records.Count(r => r != null && r.Report.old_unloaded == 1)}/{records.Count}, " +
                   $"leaked bytes total {records.Where(r => r != null).Sum(r => (long)r.Report.old_leaked_bytes)}");
            bool sameSobj = plain.Sobj.SequenceEqual(swapped.Sobj), sameHsm = plain.Hsm.SequenceEqual(swapped.Hsm);
            Report(sameSobj && sameHsm && plain.Counters == swapped.Counters, "swapped-run-equals-plain-run",
                   $"sobj state {Hash(plain.Sobj)} vs {Hash(swapped.Sobj)} ({plain.Sobj.Length} bytes), " +
                   $"hsm state {Hash(plain.Hsm)} vs {Hash(swapped.Hsm)} ({plain.Hsm.Length} bytes); swapped run: {swapped.Counters}" +
                   (sameSobj ? "" : "; sobj " + Diff(plain.Sobj, swapped.Sobj)) + (sameHsm ? "" : "; hsm " + Diff(plain.Hsm, swapped.Hsm)));

            if (allOk)
                foreach (string system in new[] { "sobj", "hsm" })
                {
                    var mine = records.Where(r => r.System == system).ToList();
                    Info($"swap-time {system}: loader mean {mine.Average(r => r.Milliseconds):F2} ms, max {mine.Max(r => r.Milliseconds):F2} ms; " +
                         $"host stall mean {mine.Average(r => r.HostMilliseconds):F2} ms, max {mine.Max(r => r.HostMilliseconds):F2} ms; " +
                         $"state {mine.Max(r => (long)r.Report.state_bytes)} bytes");
                }

            Report(BurstCompiler.IsEnabled && swapped.BurstQueries && swapped.BurstTicks, "burst-range-calls",
                   $"query_range job ran as Burst: {swapped.BurstQueries}; tick_range job ran as Burst: {swapped.BurstTicks}");
        }

        // ---- 4: rollback -----------------------------------------------------

        /// <summary>A build of `h` that passes preflight and init and fails state_load.</summary>
        static bool BuildFailing(SystemHandle h, out string library)
        {
            Directory.CreateDirectory(Path.Combine(Root, "Temp"));
            library = Path.Combine(Root, "Temp", $"libages_{h.Name}_fails.so");
            bool hsm = h.Name == HsmSystem.Name;
            uint api = hsm ? AgesHsmH.AGES_HSM_API_MAJOR : AgesSobjH.AGES_SOBJ_API_MAJOR;
            uint schema = hsm ? AgesHsmH.AGES_HSM_STATE_SCHEMA : AgesSobjH.AGES_SOBJ_STATE_SCHEMA;
            string log = BindingLayoutCheck.Run("gcc",
                $"-std=c11 -O2 -Wall -Werror -shared -fPIC -fvisibility=hidden -DFAIL_NAME=\\\"{h.Name}\\\" -DFAIL_API_MAJOR={api} -DFAIL_SCHEMA={schema} -I native/include " +
                $"\"Assets/AgesSamples/Editor/Fixtures~/fail_plugin.c\" -o \"{library}\"", Root, out int code);
            if (code != 0) Report(false, "rollback-fixture", log);
            return code == 0;
        }

        static void Rollback()
        {
            Restart();
            string temp = Path.Combine(Root, "Temp");
            Directory.CreateDirectory(temp);
            using (var sim = new VillageSim(VillageSim.Settings.Default))
            {
                for (int i = 0; i < 200; i++) sim.Tick(Step);
                foreach (SystemHandle h in new SystemHandle[] { Sobj.Handle, HsmSystem.Handle })
                {
                    if (!BuildFailing(h, out string failing)) continue;
                    string corrupt = Path.Combine(temp, $"libages_{h.Name}_corrupt.so");
                    var junk = new byte[4096];
                    new System.Random(7).NextBytes(junk);
                    File.WriteAllBytes(corrupt, junk);

                    foreach (var (path, stage, what) in new[]
                    {
                        (failing, AgesLoaderH.AGES_SWAP_STAGE_LOAD_STATE, "state_load fails"),
                        (corrupt, AgesLoaderH.AGES_SWAP_STAGE_OPEN, "corrupt image"),
                    })
                    {
                        string before = Hash(h.SaveState());
                        uint generation = h.Generation;
                        var r = HotSwap.Swap(h.Name, path);
                        string after = Hash(h.SaveState());
                        Report(!r.Succeeded && r.Report.stage == stage && h.Generation == generation && before == after,
                               "rollback", $"{h.Name}, {what}: {AgesCore.ResultName(r.Report.result)} at stage {r.Report.stage}, " +
                                           $"generation {generation} -> {h.Generation}, state {before} -> {after}");
                    }
                }
                long claims = sim.Claims, commands = sim.Machines.CommandsDispatched;
                for (int i = 0; i < 300; i++) sim.Tick(Step);
                Report(sim.Claims > claims && sim.Machines.CommandsDispatched > commands, "simulation-continues-after-rollback",
                       $"claims {claims} -> {sim.Claims}");
            }
        }

        // ---- components and windows ------------------------------------------

        sealed class Forever : IStateTask
        {
            public TaskStatus Enter(in TaskContext context) => TaskStatus.Running;
            public TaskStatus Tick(in TaskContext context, float deltaTime) => TaskStatus.Running;
            public void Exit(in TaskContext context) { }
        }

        static void Components()
        {
            Restart();
            var objects = new List<GameObject>();
            GameObject New(string name)
            {
                var go = new GameObject(name) { hideFlags = HideFlags.DontSave };
                objects.Add(go);
                return go;
            }
            try
            {
                var host = New("host").AddComponent<StateMachineHost>();
                host.Scheduler.RegisterTask("wait", new Forever());
                var asset = VillageSim.CreateBehaviour();
                var runners = new List<StateMachineRunner>();
                for (int i = 0; i < 3; i++)
                {
                    var r = New("runner " + i).AddComponent<StateMachineRunner>();
                    r.host = host;
                    r.asset = asset;
                    r.Register();
                    runners.Add(r);
                }
                host.Scheduler.Tick(Step);
                host.Scheduler.Tick(Step);
                Report(runners.All(r => r.ActivePath.StartsWith("root / idle")), "state-machine-runner", runners[0].ActivePath);

                var debugger = ScriptableObject.CreateInstance<HsmDebuggerWindow>();
                debugger.CreateGUI();
                string snapshot = debugger.Snapshot(0);
                Report(snapshot.StartsWith("3 instances") && snapshot.Contains("root / idle"), "debugger-window",
                       snapshot.Replace("\n", " / "));
                UnityEngine.Object.DestroyImmediate(debugger);
                foreach (var r in runners) r.Unregister();
                host.Scheduler.Dispose();

                var world = New("world").AddComponent<SmartObjectWorld>();
                world.Create();
                var template = ScriptableObject.CreateInstance<SmartObjectTemplate>();
                template.slots.Add(new SmartObjectTemplate.Slot { position = new Vector3(1, 0, 0) });
                var smart = New("object").AddComponent<SmartObject>();
                smart.world = world;
                smart.template = template;
                smart.Register();
                smart.transform.position = new Vector3(10, 0, 5);
                int pushed = world.FlushTransforms();
                bool found = world.TryGetSlot(smart.Handle, 0, out var info);
                var at = Sobj.Vec(info.world.pos);
                Report(pushed == 1 && found && (at - new Vector3(11, 0, 5)).magnitude < 1e-4f, "smart-object-component",
                       $"moved object pushed in a batch of {pushed}; slot now at {at}");
                smart.Unregister();
                world.DestroyWorld();
            }
            finally
            {
                foreach (var go in objects) UnityEngine.Object.DestroyImmediate(go);
            }
        }

        static void Windows()
        {
            var history = ScriptableObject.CreateInstance<SwapHistoryWindow>();
            history.CreateGUI();
            int items = history.rootVisualElement.Query<Foldout>().ToList().Count;
            Report(items == HotSwap.History.Count && items > 0, "swap-history-window", $"{items} reports listed");
            UnityEngine.Object.DestroyImmediate(history);
        }

        // ---- the swap fence for audio participants ----------------------------

        sealed unsafe class FencedParticipant : IHotSwapParticipant, IHotSwapFence
        {
            public readonly List<string> Calls = new List<string>();
            public bool Refuse;
            public IntPtr Registered, Unfenced; // the context each call was given
            public string SystemName => "sobj";
            public bool ReRegisterAssets(void* ctx, void* api) { Registered = (IntPtr)ctx; Calls.Add("register"); return true; }
            public bool Fence(string system) { Calls.Add("fence"); return !Refuse; }
            public void Unfence(string system, void* ctx, void* api, bool swapped)
            {
                Unfenced = (IntPtr)ctx;
                Calls.Add("unfence " + swapped);
            }
            public void OnSwapped(in AgesSwapReport report) => Calls.Add("swapped");
        }

        static unsafe void SwapFence()
        {
            Restart();
            var h = Sobj.Handle;
            if (!BuildFailing(h, out string failing)) return;
            var p = new FencedParticipant();
            HotSwap.Add(p);
            try
            {
                var ok = HotSwap.Swap("sobj", Variant("b", "sobj"));
                string success = string.Join(", ", p.Calls);
                bool newImage = p.Unfenced == (IntPtr)h.Context && p.Registered == p.Unfenced;

                p.Calls.Clear();
                p.Refuse = true;
                uint generation = h.Generation;
                var refused = HotSwap.Swap("sobj", Variant("a", "sobj"));
                string failedFence = string.Join(", ", p.Calls);
                bool unchanged = h.Generation == generation && !refused.Succeeded;

                p.Calls.Clear();
                p.Refuse = false;
                IntPtr old = (IntPtr)h.Context;
                var failed = HotSwap.Swap("sobj", failing);
                string failedCommit = string.Join(", ", p.Calls);
                bool oldImage = p.Unfenced == old && (IntPtr)h.Context == old && !failed.Succeeded;

                Report(ok.Succeeded && newImage && unchanged && oldImage &&
                       success == "register, fence, unfence True, swapped" && failedFence == "register, fence" &&
                       failedCommit == "register, fence, unfence False", "hotswap fence order",
                       $"success: {success}; failed fence: {failedFence}; failed commit: {failedCommit}");
            }
            finally { HotSwap.Remove(p); }
        }

        // ---- swaps wait for work in flight ------------------------------------

        static void SwapDeferral()
        {
            Restart();
            var h = Sobj.Handle;
            int notices = 0;
            void Capture(string message, string stack, LogType type)
            {
                if (message.Contains("swap sobj deferred (2 ops in flight)")) notices++;
            }
            Application.logMessageReceived += Capture;
            try
            {
                uint generation = h.Generation;
                h.BeginWork();
                h.BeginWork();
                var direct = HotSwap.Swap("sobj", Variant("b", "sobj")); // queued instead
                HotSwap.ProcessPending();
                bool held = direct == null && h.Generation == generation && notices == 0;
                System.Threading.Thread.Sleep(5100);
                HotSwap.ProcessPending();
                HotSwap.ProcessPending();
                Report(held && h.Generation == generation && notices == 1, "swap-deferred-while-working",
                       $"generation {generation} -> {h.Generation} with work in flight; {notices} notice after 5 s");
                System.Threading.Tasks.Task.Run(() => { h.EndWork(); h.EndWork(); }).Wait();
                HotSwap.ProcessPending();
                Report(h.Generation == generation + 1 && h.BuildId == "variant-b" && h.WorkInFlight == 0,
                       "swap-runs-after-work-ends", $"generation {h.Generation}, build {h.BuildId}");
                bool threw = false;
                try { h.EndWork(); }
                catch (InvalidOperationException) { threw = true; }
                Report(threw && h.WorkInFlight == 0, "unmatched-end-work", "EndWork without BeginWork throws");
            }
            finally { Application.logMessageReceived -= Capture; }
        }

        // ---- host parallel_for -----------------------------------------------

        struct ParTestApi { public uint size, version; }
        sealed class ParTestKey { }

        static unsafe SystemHandle ParTest()
        {
            return SystemHandle.Find("partest") ?? new SystemHandle<ParTestApi>("partest", "com.twest.ages", 1,
                       SharedStatic<ApiSlot<ParTestApi>>.GetOrCreate<ParTestKey>());
        }

        static unsafe long Query(SystemHandle h, string key)
        {
            long value = 0;
            fixed (byte* k = AgesCore.Utf8(key))
                AgesCore.Check(h.Desc->query(h.Context, k, &value), "query " + key);
            return value;
        }

        struct QueryJob : IJob
        {
            [NativeDisableUnsafePtrRestriction] public IntPtr Query, Context, Key;
            public NativeArray<long> Out; // [0] result code, [1] value
            public unsafe void Execute()
            {
                long value = 0;
                Out[0] = ((delegate* unmanaged[Cdecl]<void*, byte*, long*, int>)Query)((void*)Context, (byte*)Key, &value);
                Out[1] = value;
            }
        }

        static unsafe void HostParallelFor()
        {
            string library = Path.Combine(Root, "Temp", SystemPaths.FileName("partest"));
            Directory.CreateDirectory(Path.Combine(Root, "Temp"));
            string log = BindingLayoutCheck.Run("gcc",
                "-std=c11 -O2 -Wall -Werror -shared -fPIC -fvisibility=hidden -I native/include " +
                $"\"Assets/AgesSamples/Editor/Fixtures~/parallel_plugin.c\" -o \"{library}\"", Root, out int code);
            if (code != 0) { Report(false, "host-parallel-fixture", log); return; }

            var h = ParTest();
            h.Open(library);
            long flags = Query(h, "flags"), onMain = Query(h, "probe");
            Report(flags == AgesAbiH.AGES_HOST_FLAG_FRAME_PARALLEL && onMain >= 2, "host-parallel-main-thread",
                   $"flags {flags}; ranges ran on {onMain} worker indices");

            long inTask = System.Threading.Tasks.Task.Run(() => Query(h, "probe")).Result;
            Report(inTask == 1, "host-parallel-serial-off-main-thread", $"{inTask} worker index from a Task thread");

            var output = new NativeArray<long>(2, Allocator.TempJob);
            var key = AgesCore.Utf8("probe");
            fixed (byte* k = key)
                new QueryJob { Query = (IntPtr)h.Desc->query, Context = (IntPtr)h.Context, Key = (IntPtr)k, Out = output }
                    .Schedule().Complete();
            Report(output[0] == 0 && output[1] == 1, "host-parallel-serial-inside-job",
                   $"result {output[0]}, {output[1]} worker index from inside a job");
            output.Dispose();
            h.Close();
        }

        // ---- 6: re-attach ----------------------------------------------------

        static void StartReload()
        {
            Restart();
            var sim = new VillageSim(VillageSim.Settings.Default);
            for (int i = 0; i < 200; i++) sim.Tick(Step);
            HotSwap.Swap("sobj", Variant("b", "sobj")); // so that "unchanged" means more than "still 1"
            for (int i = 0; i < 100; i++) sim.Tick(Step);
            Sobj.Handle.Complete();
            HsmSystem.Handle.Complete();
            var state = new ReloadState
            {
                sobjGeneration = Sobj.Handle.Generation,
                hsmGeneration = HsmSystem.Handle.Generation,
                sobjHash = Hash(Sobj.Handle.SaveState()),
                hsmHash = Hash(HsmSystem.Handle.SaveState()),
                world = sim.World.Handle.id,
                instances = sim.Agents.Length,
                otherSobj = Variant("a", "sobj"),
            };
            ParTest().Open(Path.Combine(Root, "Temp", SystemPaths.FileName("partest")));
            sim.ReleaseManaged(); // what a reload does to managed state; native objects stay
            SessionState.SetString(ReloadKey, JsonUtility.ToJson(state));
            SessionState.SetString(StageKey, "reload");
            Info("requesting a script reload");
            EditorUtility.RequestScriptReload();
        }

        static unsafe void AfterReload()
        {
            var state = JsonUtility.FromJson<ReloadState>(SessionState.GetString(ReloadKey, ""));
            foreach (var w in Resources.FindObjectsOfTypeAll<SmartObjectWorld>())
                UnityEngine.Object.DestroyImmediate(w.gameObject);

            // The loader kept the library; its parallel_for must point into this domain.
            var par = ParTest();
            bool kept = par.TryAttach();
            long workers = kept ? Query(par, "probe") : 0;
            Report(workers >= 2, "reload-host-parallel", $"after the script reload, ranges ran on {workers} worker indices");
            if (kept) par.Close();

            var sobj = SystemHandle.Find("sobj");
            var hsm = SystemHandle.Find("hsm");
            bool dropped = s_ReloadMarker == 0 && HotSwap.History.Count == 0;
            bool attached = sobj != null && sobj.IsAttached && hsm != null && hsm.IsAttached;
            Report(dropped && attached, "reload-reattach",
                   $"managed statics reset: {dropped}; both systems found by name before first use: {attached}");
            if (!attached) return;
            string sobjHash = Hash(sobj.SaveState()), hsmHash = Hash(hsm.SaveState());
            Report(sobj.Generation == state.sobjGeneration && hsm.Generation == state.hsmGeneration &&
                   sobjHash == state.sobjHash && hsmHash == state.hsmHash, "reload-keeps-generation-and-state",
                   $"sobj gen {state.sobjGeneration} -> {sobj.Generation}, {state.sobjHash} -> {sobjHash}; " +
                   $"hsm gen {state.hsmGeneration} -> {hsm.Generation}, {state.hsmHash} -> {hsmHash}");

            // The re-bound tables work: a call into each, then a swap with the templates
            // restored from the session.
            uint count;
            AgesCore.Check(HsmSystem.Handle.Api.instance_count(HsmSystem.Handle.Context, &count), "instance_count");
            var record = HotSwap.Swap("sobj", state.otherSobj);
            Report(count == state.instances && record.Succeeded, "swap-after-reload",
                   $"{count} instances alive; sobj swap {AgesCore.ResultName(record.Report.result)}, generation {record.Report.generation}");
        }

        // ---- inspectors and the smart object debugger ------------------------

        static void Editors()
        {
            Restart();
            var made = new List<UnityEngine.Object>();
            var window = ScriptableObject.CreateInstance<EditorWindow>();
            window.Show();
            T Make<T>() where T : ScriptableObject
            {
                var o = ScriptableObject.CreateInstance<T>();
                made.Add(o);
                return o;
            }
            int built = 0;
            Editor Inspect(UnityEngine.Object o)
            {
                var editor = Editor.CreateEditor(o);
                made.Add(editor);
                var gui = editor.CreateInspectorGUI();
                window.rootVisualElement.Clear();
                if (gui != null)
                {
                    window.rootVisualElement.Add(gui);
                    gui.Bind(editor.serializedObject);
                    built++;
                }
                return editor;
            }
            try
            {
                // State tree: rename repoints references, delete takes the subtree, and Undo restores.
                var machine = VillageSim.CreateBehaviour();
                machine.hideFlags = HideFlags.None;
                made.Add(machine);
                var tree = (StateMachineAssetEditor)Inspect(machine);
                int Find(string name) => machine.states.FindIndex(s => s.name == name);
                string Names() => string.Join(",", machine.states.Select(s => s.name + "<" + s.parent));
                string original = Names();

                Undo.IncrementCurrentGroup();
                bool renamed = tree.RenameState(Find("errand"), "outing");
                bool refused = !tree.RenameState(Find("idle"), "outing");
                Report(renamed && refused && machine.states[Find("find")].parent == "outing" &&
                       machine.states[Find("idle")].transitions[0].target == "outing" &&
                       StateMachineAssetEditor.Problem(machine) == null,
                       "editor-rename-state", "children and transition targets follow the new name; a taken name is refused");
                Undo.PerformUndo();
                Report(Names() == original && machine.states[Find("idle")].transitions[0].target == "errand",
                       "editor-undo-rename", "Undo restored the tree and the targets");

                Undo.IncrementCurrentGroup();
                int added = tree.AddState("errand");
                bool childOk = machine.states[added].parent == "errand" && machine.states[added].transitions.Length == 0;
                tree.Select(added);
                Undo.IncrementCurrentGroup();
                tree.DeleteState(Find("errand"));
                bool gone = Find("find") < 0 && Find("errand") < 0 && machine.states.Count == 2;
                bool flagged = StateMachineAssetEditor.Problem(machine) != null; // idle still targets errand
                Undo.PerformUndo();
                Undo.PerformUndo();
                Report(childOk && gone && flagged && Names() == original, "editor-add-delete-state",
                       "new child starts empty; delete removes the subtree and flags the dangling target; Undo restores");

                int first = Find("find"), second = Find("claim");
                tree.MoveState(second, -1);
                Report(Find("claim") == first && Find("find") == second, "editor-move-state", "sibling order (selection priority) swapped");

                var tags = Make<TagRegistry>();
                tags.tags.Add(new TagRegistry.Tag { name = "rest" });
                tags.tags.Add(new TagRegistry.Tag { name = "rest.bench", parent = "rest" });
                var tagEditor = (TagRegistryEditor)Inspect(tags);
                Undo.IncrementCurrentGroup();
                tagEditor.Rename(0, "relax");
                bool followed = tags.tags[1].parent == "relax";
                tags.tags.Add(new TagRegistry.Tag { name = "relax" });
                bool duplicate = TagRegistryEditor.Problems(tags).Count > 0;
                Report(followed && duplicate, "editor-tags", "rename repoints children; duplicates are reported");

                var template = Make<SmartObjectTemplate>();
                Inspect(template);
                Report(SmartObjectTemplateEditor.Problems(template).Count > 0, "editor-template-checks", "an empty template is reported");

                // Component inspectors and the debugger against a running sim.
                using (var sim = new VillageSim(VillageSim.Settings.Default))
                {
                    for (int i = 0; i < 300; i++) sim.Tick(Step);
                    Inspect(sim.World);
                    Inspect(sim.Benches[0]);
                    var debugger = ScriptableObject.CreateInstance<SmartObjectDebuggerWindow>();
                    made.Add(debugger);
                    debugger.CreateGUI();
                    var rows = debugger.Rows;
                    int taken = rows.Count(r => r.Info.state != AgesSobjH.AGES_SOBJ_SLOT_FREE);
                    Report(rows.Count == 1000 && taken > 0, "editor-smart-object-debugger",
                           $"{rows.Count} slots listed, {taken} claimed or in use; \"{SmartObjectEditor.Describe(sim.Benches[0]).Replace("\n", " /")}\"");
                }
                var go = new GameObject("inspected") { hideFlags = HideFlags.DontSave };
                made.Add(go);
                Inspect(go.AddComponent<StateMachineRunner>());
                Inspect(go.AddComponent<StateMachineHost>());
                Inspect(go.AddComponent<VillageDemo>());
                Report(built == 8, "editor-inspectors-build", $"{built}/8 UI Toolkit inspectors built and bound");
            }
            finally
            {
                window.Close();
                foreach (var o in made)
                    if (o != null) UnityEngine.Object.DestroyImmediate(o);
            }
        }

        // ---- Play Mode: frame hook, file watcher, the sample scene -------------

        const string PlayKey = "Ages.Validation.Play";

        [Serializable]
        class PlayState
        {
            public int step;
            public double since;
            public long claims;
            public int errors;
        }

        static void StartPlayMode()
        {
            SessionState.SetString(StageKey, "play");
            try
            {
                foreach (SystemHandle h in new SystemHandle[] { Sobj.Handle, HsmSystem.Handle })
                    if (h.TryAttach()) h.Close(); // the demo loads them itself, from native/out/<preset>/
                Sobj.ForgetTemplates();
                HsmSystem.ForgetAssets();
                HotSwapWatcher.Enabled = true;
                if (!File.Exists(VillageSceneBuilder.ScenePath)) VillageSceneBuilder.Create();
                UnityEditor.SceneManagement.EditorSceneManager.OpenScene(VillageSceneBuilder.ScenePath);
                SessionState.SetString(PlayKey, JsonUtility.ToJson(new PlayState { since = EditorApplication.timeSinceStartup }));
                EditorApplication.update += PlayStep;
                EditorApplication.EnterPlaymode();
            }
            catch (Exception e)
            {
                Report(false, "play-mode", "exception: " + e);
                Finish();
            }
        }

        static void CountErrors(string message, string stack, LogType type)
        {
            if (type != LogType.Exception && type != LogType.Error) return;
            var s = JsonUtility.FromJson<PlayState>(SessionState.GetString(PlayKey, "{}"));
            s.errors++;
            SessionState.SetString(PlayKey, JsonUtility.ToJson(s));
        }

        static string Backup => Path.Combine(Root, "Temp/libages_sobj.before.so");

        static void PlayStep()
        {
            var s = JsonUtility.FromJson<PlayState>(SessionState.GetString(PlayKey, "{}"));
            double waited = EditorApplication.timeSinceStartup - s.since;
            string dev = SystemPaths.DevOutput("sobj");
            VillageDemo demo = null;
            if (EditorApplication.isPlaying) demo = UnityEngine.Object.FindAnyObjectByType<VillageDemo>();

            void Next()
            {
                var now = JsonUtility.FromJson<PlayState>(SessionState.GetString(PlayKey, "{}"));
                s.errors = now.errors;
                s.step++;
                s.since = EditorApplication.timeSinceStartup;
                SessionState.SetString(PlayKey, JsonUtility.ToJson(s));
            }

            try
            {
                if (waited > 90) throw new TimeoutException($"play mode step {s.step} did not finish");
                switch (s.step)
                {
                    case 0: // wait for the scene to run, and for the watcher to take its baseline
                        if (demo == null || demo.Sim == null || demo.Sim.Frame < 30 || waited < 3) return;
                        Application.logMessageReceived += CountErrors;
                        s.claims = demo.Sim.Claims;
                        File.Copy(dev, Backup, true);
                        File.Copy(Variant("b", "sobj"), dev, true); // a new build lands
                        Next();
                        break;
                    case 1:
                        if (Sobj.Handle.BuildId != "variant-b") return;
                        Report(true, "play-mode-file-watcher",
                               $"a new libages_sobj.so in native/out was swapped in after {waited:F1} s (generation {Sobj.Handle.Generation})");
                        HotSwap.Request("hsm", Variant("b", "hsm")); // runs in the PlayerLoop hook
                        Next();
                        break;
                    case 2:
                        if (HsmSystem.Handle.BuildId != "variant-b" || waited < 4) return;
                        Report(demo != null && demo.Sim.Claims > s.claims && s.errors == 0, "play-mode-village",
                               $"claims {s.claims} -> {demo.Sim.Claims} across both swaps, {demo.Sim.Releases} releases, " +
                               $"{s.errors} errors, queries Burst {demo.Sim.QueriesRanAsBurst}");
                        Screenshot(demo);
                        File.Copy(Backup, dev, true);
                        EditorApplication.ExitPlaymode();
                        Next();
                        break;
                    case 3:
                        if (EditorApplication.isPlaying) return;
                        EndPlayMode();
                        break;
                }
            }
            catch (Exception e)
            {
                Report(false, "play-mode", "exception: " + e);
                if (File.Exists(Backup)) File.Copy(Backup, dev, true);
                if (EditorApplication.isPlaying) EditorApplication.ExitPlaymode();
                EndPlayMode();
            }
        }

        static void EndPlayMode()
        {
            EditorApplication.update -= PlayStep;
            Application.logMessageReceived -= CountErrors;
            SessionState.SetString(StageKey, "");
            Finish();
        }

        static void Screenshot(VillageDemo demo)
        {
            var camera = Camera.main;
            if (camera == null || SystemInfo.graphicsDeviceType == UnityEngine.Rendering.GraphicsDeviceType.Null) return;
            var target = new RenderTexture(1280, 720, 24);
            var request = new UnityEngine.Rendering.RenderPipeline.StandardRequest { destination = target };
            // The first render of a batch session comes out with the lit meshes black; keep a later one.
            for (int i = 0; i < 3; i++)
            {
                demo.Draw();
                UnityEngine.Rendering.RenderPipeline.SubmitRenderRequest(camera, request);
            }
            RenderTexture.active = target;
            var image = new Texture2D(target.width, target.height, TextureFormat.RGB24, false);
            image.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
            RenderTexture.active = null;
            File.WriteAllBytes(Path.Combine(Root, "Logs/village.png"), image.EncodeToPNG());
            UnityEngine.Object.Destroy(image);
            target.Release();
            Info("screenshot written to Logs/village.png");
        }

        // ---- 8: licence, build gate, player -----------------------------------

        static void LicenceAndPlayer()
        {
            const string acceptance = "UserSettings/AgesLicenseAcceptance.json";
            const string settings = "ProjectSettings/AgesSettings.json";
            // Put the owner's own choices back afterwards: a test must not accept a licence for them.
            string savedAcceptance = File.Exists(acceptance) ? File.ReadAllText(acceptance) : null;
            string savedSettings = File.Exists(settings) ? File.ReadAllText(settings) : null;
            string player = Path.Combine(Root, "Builds/AgesVillage/AgesVillage.x86_64");
            var refusals = new List<string>();
            void Capture(string message, string stack, LogType type)
            {
                if (message.Contains(AgesLicenseGate.Refusal)) refusals.Add(message);
            }
            try
            {
                AgesLicense.Revoke();
                var about = AboutWindow.Open();
                about.CreateGUI();
                var accept = about.rootVisualElement.Q<Button>("accept");
                int paragraphs = about.rootVisualElement.Q<ScrollView>().Query<Label>().ToList().Count;
                Report(accept != null && paragraphs > 20 && !AgesLicense.Accepted, "about-window",
                       $"opens with the fork notice, {paragraphs} EULA paragraphs and the accept button; not yet accepted " +
                       "(batch mode: the first-import auto-open only logs)");

                if (!File.Exists(VillageSceneBuilder.ScenePath)) VillageSceneBuilder.Create();

                AgesLicenseGate.blockBuildsUntilAccepted = true;
                Application.logMessageReceived += Capture;
                var refused = Build(player);
                Application.logMessageReceived -= Capture;
                bool saidWhy = refusals.Count > 0 ||
                               (refused != null && refused.steps.SelectMany(s => s.messages).Any(m => m.content.Contains(AgesLicenseGate.Refusal)));
                Report((refused == null || refused.summary.result != BuildResult.Succeeded) && saidWhy, "build-refused-before-acceptance",
                       $"result {(refused == null ? "exception" : refused.summary.result.ToString())}, refusal shown: {saidWhy}");

                AgesLicenseGate.blockBuildsUntilAccepted = false;
                new AgesLicenseGate().OnPreprocessBuild(null); // throws if it still blocks
                Report(true, "build-gate-notice-only", "with the setting off the gate only logs the notice");
                AgesLicenseGate.blockBuildsUntilAccepted = true;

                using (var click = NavigationSubmitEvent.GetPooled())
                {
                    click.target = accept;
                    accept.SendEvent(click);
                }
                bool clicked = AgesLicense.Accepted;
                if (!clicked) AgesLicense.Accept();
                Report(AgesLicense.Accepted && File.Exists(acceptance), "acceptance-recorded",
                       $"{acceptance} written ({(clicked ? "by the window's button" : "by AgesLicense.Accept; the click could not be simulated")})");
                about.Close();

                var built = Build(player);
                Report(built != null && built.summary.result == BuildResult.Succeeded, "build-allowed-after-acceptance",
                       built == null ? "exception" : $"{built.summary.result}, {built.summary.totalErrors} errors");
                if (built != null && built.summary.result == BuildResult.Succeeded) RunPlayer(player);
            }
            finally
            {
                Application.logMessageReceived -= Capture;
                Restore(acceptance, savedAcceptance);
                Restore(settings, savedSettings);
            }
        }

        static void Restore(string path, string text)
        {
            if (text != null) File.WriteAllText(path, text);
            else if (File.Exists(path)) File.Delete(path);
        }

        static BuildReport Build(string location)
        {
            try
            {
                return BuildPipeline.BuildPlayer(new BuildPlayerOptions
                {
                    scenes = new[] { VillageSceneBuilder.ScenePath },
                    locationPathName = location,
                    target = BuildTarget.StandaloneLinux64,
                });
            }
            catch (Exception e)
            {
                Debug.Log("AGES-INFO build threw: " + e.Message);
                return null;
            }
        }

        static void RunPlayer(string player)
        {
            string data = Path.Combine(Path.GetDirectoryName(player), Path.GetFileNameWithoutExtension(player) + "_Data");
            var libraries = Directory.GetFiles(data, "*ages_*", SearchOption.AllDirectories)
                .Where(f => f.EndsWith(".so") || f.EndsWith(".dll")).Select(f => f.Substring(Root.Length + 1)).OrderBy(f => f).ToList();
            Info("player plugin files: " + string.Join(", ", libraries));
            string logPath = Path.Combine(Root, "Logs/player.log");
            File.Delete(logPath);
            using (var p = Process.Start(new ProcessStartInfo(player, $"-batchmode -nographics -agesProbe 600 -logFile \"{logPath}\"")
                   { UseShellExecute = false }))
            {
                bool done = p.WaitForExit(300000);
                if (!done) p.Kill();
                string line = File.Exists(logPath)
                    ? File.ReadLines(logPath).FirstOrDefault(l => l.StartsWith("AGES-PLAYER-"))
                    : null;
                Report(done && p.ExitCode == 0 && line != null && line.StartsWith("AGES-PLAYER-PASS"), "linux-player-run",
                       line ?? $"no probe line (finished: {done})");
            }
        }
    }
}
