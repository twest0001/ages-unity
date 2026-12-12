// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Linq;
using Ages.Audiograph.EditorTools;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Audiograph.Tests
{
    /// <summary>
    /// A graph authored through the Graph Toolkit API (parameters, local variable,
    /// output variable, subgraph), saved, imported and checked by the library:
    ///   -executeMethod Ages.Audiograph.Tests.ValidateImporter.Run
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class ValidateImporter
    {
        const string Folder = "Assets/AgesAudioGraphImportTest";
        const string Asset = Folder + "/Test.agesaudiograph";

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
                if (!OpNodeGenerator.IsCurrent()) Fail("OpNodes.g.cs is not what the library gives; regenerate it");
                Directory.CreateDirectory(Folder);
                AssetDatabase.Refresh();
                Author();
                AssetDatabase.ImportAsset(Asset, ImportAssetOptions.ForceUpdate);
                Verify();
            }
            catch (Exception e) { Fail("exception: " + e); }
            finally { AssetDatabase.DeleteAsset(Folder); }
            Debug.Log(s_Failures == 0
                ? "AGES-PASS audiograph importer | graph with variables and a subgraph imports and registers"
                : $"AGES-FAIL audiograph importer | {s_Failures} failed");
            return s_Failures;
        }

        static void Fail(string what)
        {
            s_Failures++;
            Debug.LogError("AGES-FAIL " + what);
        }

        static OpNode Op(string name) =>
            typeof(OpNode).Assembly.GetTypes()
                .Where(t => t.IsSubclassOf(typeof(OpNode)) && !t.IsAbstract)
                .Select(t => (OpNode)Activator.CreateInstance(t))
                .First(n => n.OpName == name);

        static IPort In(INode node, string vertex) => node.GetInputPortByName(OpNode.InputPrefix + vertex);
        static IPort Out(INode node, string vertex) => node.GetOutputPortByName(OpNode.OutputPrefix + vertex);

        static void Author()
        {
            var graph = GraphDatabase.CreateGraph<AudioGraphAsset>(Asset);
            graph.UndoBeginRecordGraph("Author test graph");

            var cutoff = graph.CreateVariable("Cutoff", 800f, VariableKind.Input);
            var level = graph.CreateVariable("Level", 0.5f, VariableKind.Local);
            var shown = graph.CreateVariable("Shown", 0f, VariableKind.Output);

            var filter = Op("ages.filter.biquad");
            var delay = Op("ages.delay.delay");
            var output = new AudioOutputNode();
            var play = new OnPlayNode();
            graph.AddNode(filter);
            graph.AddNode(delay);
            graph.AddNode(output);
            graph.AddNode(play);

            graph.Connect(graph.AddVariableNode(cutoff, new Vector2(-300, 0)).GetOutputPorts().First(),
                In(filter, "Cutoff Frequency"));
            graph.Connect(graph.AddVariableNode(level, new Vector2(-300, 100)).GetOutputPorts().First(),
                In(delay, "Feedback"));
            graph.Connect(graph.AddVariableNode(cutoff, new Vector2(-300, 200)).GetOutputPorts().First(),
                graph.AddVariableNode(level, new Vector2(0, 200), VariableNodeMode.Set).GetInputPorts().First());
            graph.Connect(graph.AddVariableNode(cutoff, new Vector2(-300, 300)).GetOutputPorts().First(),
                graph.AddVariableNode(shown, new Vector2(0, 300)).GetInputPorts().First());

            graph.Connect(Out(filter, "Out"), In(delay, "In"));
            graph.Connect(play.GetOutputPortByName(OnPlayNode.Port), In(delay, "Reset"));
            if (!In(delay, "Delay Time").TrySetValue(0.25)) Fail("could not set the delay time on the port");

            // A local subgraph with one delay in it, between the delay and the right channel.
            var call = graph.CreateLocalSubgraphNode<AudioGraphAsset>("Echo", new Vector2(300, 100));
            var inner = (AudioGraphAsset)call.GetSubgraph();
            var innerIn = inner.CreateVariable("In", typeof(AudioSignal), null, VariableKind.Input);
            var innerOut = inner.CreateVariable("Out", typeof(AudioSignal), null, VariableKind.Output);
            var innerDelay = Op("ages.delay.delay");
            inner.AddNode(innerDelay);
            inner.Connect(inner.AddVariableNode(innerIn, new Vector2(-300, 0)).GetOutputPorts().First(),
                In(innerDelay, "In"));
            inner.Connect(Out(innerDelay, "Out"),
                inner.AddVariableNode(innerOut, new Vector2(300, 0)).GetInputPorts().First());

            var callIn = ((INode)call).GetInputPorts().FirstOrDefault();
            var callOut = ((INode)call).GetOutputPorts().FirstOrDefault();
            if (callIn == null || callOut == null) Fail("the subgraph node has no ports");
            else
            {
                Debug.Log($"AGES-INFO subgraph ports: '{callIn.Name}'/'{callIn.DisplayName}', " +
                          $"'{callOut.Name}'/'{callOut.DisplayName}'");
                graph.Connect(Out(delay, "Out"), callIn);
                graph.Connect(callOut, output.GetInputPortByName(AudioOutputNode.ChannelPort(1)));
            }
            graph.Connect(Out(delay, "Out"), output.GetInputPortByName(AudioOutputNode.ChannelPort(0)));

            graph.UndoEndRecordGraph();
            GraphDatabase.SaveGraph(graph);
        }

        static void Verify()
        {
            var asset = AssetDatabase.LoadAssetAtPath<AgesAudioGraph>(Asset);
            if (asset == null)
            {
                Fail("the importer made no AgesAudioGraph main asset");
                return;
            }
            if (asset.Blob.Length == 0)
            {
                Fail("the graph did not compile (see the import errors above)");
                return;
            }
            string inputs = string.Join(",", asset.Inputs.Select(v => v.name).OrderBy(n => n, StringComparer.Ordinal));
            string outputs = string.Join(",", asset.Outputs.Select(v => v.name));
            if (inputs != "Cutoff,Play") Fail("inputs are " + inputs);
            if (outputs != "Left,Right,Shown") Fail("outputs are " + outputs);
            if (asset.Channels != 2) Fail("channels " + asset.Channels);
            if (!GraphCompiler.DryRun(asset.Blob, out string error)) Fail(error);

            // Two delays: the top one and the one flattened out of the subgraph.
            var graph = GraphDatabase.LoadGraph<AudioGraphAsset>(Asset);
            var converted = GraphConverter.Convert(graph, OpCatalog.Current);
            int delays = converted.document.nodes.Count(n => n.op == "ages.delay.delay");
            if (delays != 2) Fail($"{delays} delay nodes after flattening, want 2");
        }
    }
}
