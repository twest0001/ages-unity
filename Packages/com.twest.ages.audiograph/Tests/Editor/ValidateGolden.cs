// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using UnityEditor;
using UnityEngine;

namespace Ages.Audiograph.Tests
{
    /// <summary>
    /// The three native sample graphs, rendered offline through the audio shim,
    /// hash to the native golden values (native/systems/audiograph/tests/m1_graphs.hpp
    /// is the recipe):
    ///   -executeMethod Ages.Audiograph.Tests.ValidateGolden.Run
    /// </summary>
    public static unsafe class ValidateGolden
    {
        const string Data = "native/systems/audiograph/tests/data/";
        const int Rate = 48000, Block = 480, Channels = 2, Frames = 480000, Call = 1024;
        const int Footsteps = 16, Spacing = 24000, ClickFrames = 2400;
        const int Bus = AudioShim.MaxBuses - 1; // no mixer effect of the project listens here
        const ulong ClickId = 1;

        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Run the check and print the result line; returns the number of failures.</summary>
        public static int Check()
        {
            int failures = 0;
            var go = new GameObject("golden render world") { hideFlags = HideFlags.HideAndDontSave };
            try
            {
                var want = File.ReadAllLines(Path.GetFullPath(Data + "golden_m1.txt"))
                    .Select(l => l.Split(' ')).Where(w => w.Length == 2).ToDictionary(w => w[0], w => w[1]);
                var world = go.AddComponent<AgesAudioGraphWorld>();
                world.Attach(); // OnEnable does not run in edit mode; this binds the shim to the library
                try
                {
                    RegisterClick();
                    foreach (var name in new[] { "synth_pad", "footsteps", "drone" })
                    {
                        string got = Hash(Render(name));
                        if (got == want[name]) continue;
                        failures++;
                        Debug.LogError($"AGES-FAIL golden {name}: {got}, want {want[name]}");
                    }
                }
                finally
                {
                    var handle = AudioGraphSystem.Open();
                    handle.Api.buffer_unregister(handle.Context, ClickId);
                    world.Shutdown();
                }
            }
            catch (Exception e)
            {
                failures++;
                Debug.LogError("AGES-FAIL golden exception: " + e);
            }
            finally { UnityEngine.Object.DestroyImmediate(go); }
            Debug.Log(failures == 0
                ? "AGES-PASS audiograph golden | synth_pad, footsteps and drone through the shim match the native hashes"
                : $"AGES-FAIL audiograph golden | {failures} failed");
            return failures;
        }

        static string Hash(float[] samples)
        {
            var bytes = new byte[samples.Length * sizeof(float)];
            Buffer.BlockCopy(samples, 0, bytes, 0, bytes.Length);
            using (var sha = SHA256.Create())
                return BitConverter.ToString(sha.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
        }

        // Decaying noise from integer arithmetic, as the native recipe makes it.
        static void RegisterClick()
        {
            var click = new float[ClickFrames];
            uint s = 12345;
            for (int n = 0; n < ClickFrames; n++)
            {
                s = unchecked(s * 1103515245u + 12345u);
                int r = (int)((s >> 16) & 0x7FFF) - 16384;
                long w = ClickFrames - n;
                click[n] = (int)(r * w * w / 5760000) / 32768f;
            }
            var handle = AudioGraphSystem.Open();
            fixed (float* p = click)
            {
                var desc = new AgesAgBufferDesc
                {
                    size = (uint)sizeof(AgesAgBufferDesc), version = 1, frames = p, frame_count = ClickFrames,
                    channels = 1, sample_rate = Rate, format = AgesAudiographH.AGES_AG_PCM_F32,
                };
                AgesCore.Check(handle.Api.buffer_register(handle.Context, ClickId, &desc), "buffer_register");
            }
        }

        static float[] Render(string name)
        {
            var handle = AudioGraphSystem.Open();
            ulong graph = AgesAudioGraph.StableId("golden:" + name);
            byte[] blob = File.ReadAllBytes(Path.GetFullPath(Data + name + ".agraph"));
            fixed (byte* p = blob)
            {
                var view = new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 };
                AgesCore.Check(handle.Api.graph_register(handle.Context, graph, view, 0), "graph_register");
            }

            bool footsteps = name == "footsteps";
            var instances = new AgesAgInstance[footsteps ? Footsteps : 1];
            var voices = new int[instances.Length];
            try
            {
                for (int k = 0; k < instances.Length; k++)
                {
                    var desc = new AgesAgInstanceDesc
                    {
                        size = (uint)sizeof(AgesAgInstanceDesc), version = AgesAudiographH.AGES_AG_INSTANCE_DESC_VERSION,
                        graph_id = graph, sample_rate = Rate, block_frames = Block, seed = (ulong)k + 1,
                        flags = footsteps ? 0u : AgesAudiographH.AGES_AG_INSTANCE_PLAY,
                    };
                    AgesAgInstance instance;
                    AgesCore.Check(handle.Api.instance_create(handle.Context, &desc, &instance), "instance_create");
                    instances[k] = instance;
                    var voice = new ShimVoiceDesc
                    {
                        size = (uint)sizeof(ShimVoiceDesc), version = 1, instance = instance, sample_rate = Rate,
                        channels = Channels, max_frames = Call, bus = footsteps ? Bus : -1,
                    };
                    voices[k] = AudioShim.ages_ag_shim_voice_add(&voice);
                    if (voices[k] <= 0) AgesCore.Check(voices[k], "ages_ag_shim_voice_add");
                    if (footsteps) Post(instance, AgesAudiographH.AGES_AG_CMD_TRIGGER, 0, (ulong)(Spacing * k), 0f);
                }
                if (name == "synth_pad")
                {
                    const int cutoff = 1;
                    Post(instances[0], AgesAudiographH.AGES_AG_CMD_SET, cutoff, 0, 800f);
                    Post(instances[0], AgesAudiographH.AGES_AG_CMD_SET, cutoff, 160000, 2000f);
                    Post(instances[0], AgesAudiographH.AGES_AG_CMD_SET, cutoff, 320000, 6000f);
                }

                var output = new float[Frames * Channels];
                AudioShim.ages_ag_shim_stats_reset();
                for (int at = 0; at < Frames; at += Call)
                {
                    int n = Math.Min(Call, Frames - at);
                    fixed (float* p = &output[at * Channels])
                    {
                        int result = footsteps
                            ? AudioShim.ages_ag_shim_render_bus(Bus, p, n, Channels) // adds every voice to zeros
                            : AudioShim.ages_ag_shim_render_voice_into(voices[0], p, n, Channels);
                        AgesCore.Check(result, "shim render");
                    }
                }
                uint errors = AudioShim.Stats().render_errors;
                if (errors != 0) throw new InvalidOperationException($"{name}: {errors} render errors");
                return output;
            }
            finally
            {
                for (int k = 0; k < instances.Length; k++)
                {
                    // The voice goes first: it returns once nothing renders the instance.
                    if (voices[k] > 0) AudioShim.ages_ag_shim_voice_remove(voices[k]);
                    if (instances[k].id != 0) handle.Api.instance_destroy(handle.Context, instances[k]);
                }
                handle.Api.graph_unregister(handle.Context, graph);
                ulong freed;
                handle.Api.collect(handle.Context, &freed);
            }
        }

        static void Post(AgesAgInstance instance, int kind, int index, ulong at, float value)
        {
            var handle = AudioGraphSystem.Open();
            var command = new AgesAgCommand { instance = instance, kind = kind, index = (uint)index, at_frame = at };
            if (kind == AgesAudiographH.AGES_AG_CMD_SET)
            {
                command.bits = unchecked((uint)BitConverter.SingleToInt32Bits(value));
                command.type = AgesAudiographH.AGES_AG_TYPE_FLOAT;
            }
            AgesCore.Check(handle.Api.instance_post(handle.Context, &command, 1), "instance_post");
        }
    }
}
