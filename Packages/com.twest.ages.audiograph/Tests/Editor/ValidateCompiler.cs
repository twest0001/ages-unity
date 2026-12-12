// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Ages.Audiograph.EditorTools;
using UnityEditor;
using UnityEngine;

namespace Ages.Audiograph.Tests
{
    /// <summary>
    /// The C# graph compiler against the native blob builder, byte for byte, the
    /// library's own check of the result, and the compiler's error messages:
    ///   -executeMethod Ages.Audiograph.Tests.ValidateCompiler.Run
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class ValidateCompiler
    {
        const string Data = "Packages/com.twest.ages.audiograph/Tests/Editor/Data~/";

        static int s_Failures;

        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Run the checks and print the result line; returns the number of failures.</summary>
        public static int Check()
        {
            s_Failures = 0;
            try
            {
                Matches("probe", Data + "probe.agraph");
                // The native sample graphs (tests/m1_graphs.hpp), written again as documents.
                foreach (var name in new[] { "synth_pad", "footsteps", "drone" })
                    Matches(name, "native/systems/audiograph/tests/data/" + name + ".agraph");
                Errors();
            }
            catch (Exception e) { Fail("exception: " + e); }
            Debug.Log(s_Failures == 0
                ? "AGES-PASS audiograph compiler | native bytes, library check, error cases"
                : $"AGES-FAIL audiograph compiler | {s_Failures} failed");
            return s_Failures;
        }

        static void Fail(string what)
        {
            s_Failures++;
            Debug.LogError("AGES-FAIL " + what);
        }

        static GraphDocument Load(string name) =>
            JsonUtility.FromJson<GraphDocument>(File.ReadAllText(Path.GetFullPath(Data + name + ".json")));

        static void Matches(string name, string blob)
        {
            var result = GraphCompiler.Compile(Load(name), OpCatalog.Current);
            foreach (var d in result.diagnostics) Debug.Log("AGES-INFO " + name + ": " + d);
            if (!result.Ok)
            {
                Fail(name + ": did not compile");
                return;
            }

            byte[] want = File.ReadAllBytes(Path.GetFullPath(blob));
            int diff = -1;
            for (int i = 0; i < Math.Min(want.Length, result.blob.Length) && diff < 0; i++)
                if (want[i] != result.blob[i]) diff = i;
            if (diff >= 0 || want.Length != result.blob.Length)
                Fail($"{name}: blob differs from the native one ({result.blob.Length} bytes, want {want.Length}, " +
                     $"first difference at {diff})");

            if (!GraphCompiler.DryRun(result.blob, out string error)) Fail(name + ": " + error);

            var again = GraphCompiler.Compile(Load(name), OpCatalog.Current);
            if (!again.Ok || Convert.ToBase64String(again.blob) != Convert.ToBase64String(result.blob))
                Fail(name + ": a second compile gave other bytes");
        }

        static void Errors()
        {
            Rejects("unknown node type", "unknown node type", d => d.nodes[1].op = "ages.nothing");
            Rejects("unknown input", "has no input", d => d.nodes[1].pins[0].name = "Nope");
            Rejects("type mismatch", "cannot connect",
                d => d.nodes[2].pins[0] = new DocPin { name = "In", from = "getFb.Value" });
            Rejects("missing node", "unknown node", d => d.nodes[2].pins[0].from = "ghost.Out");
            Rejects("bad value", "is not a Float", d => d.inputs[0].value = "loud");
            Rejects("feedback loop", "feedback loop",
                d => d.nodes[1].pins.Add(new DocPin { name = "In", from = "plate.Out Left" }));
            Rejects("layout", "layout", d => d.layout = "Mono");
            Rejects("role", "does not fit", d => d.inputs[0].role = "Play");
            Rejects("variable type", "the node is", d => d.variables[0].type = "Int32");
        }

        static void Rejects(string what, string expected, Action<GraphDocument> damage)
        {
            var doc = Load("probe");
            damage(doc);
            var result = GraphCompiler.Compile(doc, OpCatalog.Current);
            if (result.Ok) Fail($"{what}: compiled although it should not");
            else if (!result.diagnostics.Exists(d => d.Message.Contains(expected)))
                Fail($"{what}: no message containing '{expected}', got: {string.Join("; ", result.diagnostics)}");
        }
    }
}
