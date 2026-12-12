// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Diagnostics;
using System.Threading;
using Ages.Audiograph.EditorTools;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace Ages.Audiograph.Tests
{
    /// <summary>
    /// Hot swaps of the audio library while a simulated audio thread renders a
    /// voice of the real world through the shim: no underrun, and the output is
    /// the same, sample for sample, as without the swaps.
    ///   -executeMethod Ages.Audiograph.Tests.ValidateFence.Run
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class ValidateFence
    {
        const int Block = 256, Blocks = 400, Swaps = 8;

        static int s_Failures;

        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        public static int Check()
        {
            s_Failures = 0;
            string detail = "";
            var go = new GameObject("fence test world") { hideFlags = HideFlags.HideAndDontSave };
            var asset = ScriptableObject.CreateInstance<AgesAudioGraph>();
            try
            {
                var compiled = GraphCompiler.Compile(Document(), OpCatalog.Current);
                foreach (var d in compiled.diagnostics) Debug.Log("AGES-INFO fence graph: " + d);
                if (!compiled.Ok) throw new InvalidOperationException("the test graph did not compile");
                compiled.Apply(asset, AgesAudioGraph.StableId("test:fence"));

                var world = go.AddComponent<AgesAudioGraphWorld>();
                world.Attach(); // OnEnable does not run in edit mode
                if (world.DspFrames < Block)
                    throw new InvalidOperationException($"DSP buffer of {world.DspFrames} frames is below the test's block");
                try
                {
                    float[] still = Render(world, asset, swaps: 0, out _);
                    float[] swapped = Render(world, asset, Swaps, out detail);
                    int diff = -1;
                    for (int i = 0; i < still.Length && diff < 0; i++)
                        if (BitConverter.SingleToInt32Bits(still[i]) != BitConverter.SingleToInt32Bits(swapped[i]))
                            diff = i;
                    if (diff >= 0) Fail($"output differs from the swap-free render from sample {diff}");
                    float peak = 0;
                    foreach (float s in still) peak = Math.Max(peak, Math.Abs(s));
                    if (peak < 0.1f) Fail($"the test voice is silent (peak {peak})");
                }
                finally { world.Shutdown(); }
            }
            catch (Exception e) { Fail("exception: " + e); }
            finally
            {
                UnityEngine.Object.DestroyImmediate(go);
                UnityEngine.Object.DestroyImmediate(asset);
            }
            Debug.Log(s_Failures == 0
                ? "AGES-PASS audiograph fence | " + detail
                : $"AGES-FAIL audiograph fence | {s_Failures} failed {detail}");
            return s_Failures;
        }

        static void Fail(string what)
        {
            s_Failures++;
            Debug.LogError("AGES-FAIL " + what);
        }

        static GraphDocument Document()
        {
            var doc = new GraphDocument();
            doc.nodes.Add(new DocNode { id = "sine", op = "ages.osc.sine.audio" });
            doc.nodes.Add(new DocNode { id = "echo", op = "ages.delay.delay" });
            doc.nodes[0].pins.Add(new DocPin { name = "Frequency", value = "523.25" });
            doc.nodes[1].pins.Add(new DocPin { name = "In", from = "sine.Audio" });
            doc.nodes[1].pins.Add(new DocPin { name = "Delay Time", value = "0.11" });
            doc.nodes[1].pins.Add(new DocPin { name = "Dry Level", value = "0.5" });
            doc.nodes[1].pins.Add(new DocPin { name = "Wet Level", value = "0.5" });
            doc.nodes[1].pins.Add(new DocPin { name = "Feedback", value = "0.6" });
            doc.outputs.Add(new DocOutput { name = "Mono", type = "Audio", role = "Channel0", from = "echo.Out" });
            return doc;
        }

        // The render loop stands in for Unity's audio thread: one block per block period.
        static float[] Render(AgesAudioGraphWorld world, AgesAudioGraph graph, int swaps, out string detail)
        {
            var settings = VoiceSettings.Default;
            settings.seed = 1;
            var voice = world.CreateVoice(graph, settings);
            AudioShim.ages_ag_shim_stats_reset();

            var output = new float[Block * Blocks];
            int shimId = voice.ShimId, rate = world.SampleRate;
            int rendered = 0, errors = 0;
            var thread = new Thread(() =>
            {
                var clock = Stopwatch.StartNew();
                for (int b = 0; b < Blocks; b++)
                {
                    fixed (float* p = &output[b * Block])
                        if (AudioShim.ages_ag_shim_render_voice_into(shimId, p, Block, 1) < 0)
                            Interlocked.Increment(ref errors);
                    Interlocked.Increment(ref rendered);
                    double due = (b + 1) * (double)Block / rate;
                    while (clock.Elapsed.TotalSeconds < due) Thread.Sleep(1);
                }
            }) { IsBackground = true, Priority = System.Threading.ThreadPriority.Highest };
            thread.Start();

            float worst = 0;
            double slowest = 0;
            int done = 0;
            for (int s = 1; s <= swaps; s++)
            {
                while (Volatile.Read(ref rendered) < s * Blocks / (swaps + 2)) Thread.Sleep(1);
                var record = HotSwap.Swap(AudioGraphSystem.Name);
                if (record == null || !record.Succeeded)
                {
                    Fail($"swap {s} failed ({record?.Report.result})");
                    break;
                }
                done++;
                worst = Math.Max(worst, world.LastSwapUnderrunMs);
                slowest = Math.Max(slowest, record.HostMilliseconds);
            }
            thread.Join();

            var stats = AudioShim.Stats();
            if (errors > 0 || stats.render_errors > 0) Fail($"{errors}/{stats.render_errors} render errors");
            if (stats.underruns > 0 || worst > 0) Fail($"{stats.underruns} underruns, gap {worst:0.0} ms");
            if (done != swaps) Fail($"{done} of {swaps} swaps happened");
            voice.Dispose();
            detail = $"{done} swaps during {Blocks * (double)Block / rate:0.0} s, 0 ms underrun, " +
                     $"slowest swap {slowest:0.0} ms, bit-exact";
            return output;
        }
    }
}
