// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Texgraph.Editor;
using NUnit.Framework;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Texgraph.Tests
{
    /// <summary>The node graph editor: node classes, the importer, parameters, diagnostics, baking.</summary>
    public sealed class TextureGraphEditorTests
    {
        const string Folder = "Assets/AgesTexgraphGraphTest";
        const string Sample = Folder + "/Sample.agtg";

        [SetUp]
        public void SetUp()
        {
            AssetDatabase.DeleteAsset(Folder);
            AssetDatabase.CreateFolder("Assets", "AgesTexgraphGraphTest");
        }

        [TearDown]
        public void TearDown() => AssetDatabase.DeleteAsset(Folder);

        static TextureGraphAsset ImportSample()
        {
            TextureGraphDocumentSample.Author(Sample);
            AssetDatabase.ImportAsset(Sample, ImportAssetOptions.ForceUpdate);
            return AssetDatabase.LoadAssetAtPath<TextureGraphAsset>(Sample);
        }

        [Test]
        public void GeneratedNodeClassesMatchTheLibrary() =>
            Assert.IsTrue(OpNodeGenerator.IsCurrent(), "OpNodes.g.cs is stale; run Tools > AGES > Texture Graph > Regenerate Node Classes");

        [Test]
        public void EveryCatalogueOpHasANodeClass()
        {
            var classes = typeof(OpNode).Assembly.GetTypes()
                .Where(t => t.IsSubclassOf(typeof(OpNode)) && !t.IsAbstract)
                .Select(t => ((OpNode)System.Activator.CreateInstance(t)).OpName).ToHashSet();
            foreach (var op in TextureGraphCatalogue.Load().Keys)
                Assert.IsTrue(classes.Contains(op), "no node class for " + op);
        }

        [Test]
        public void EnumPinsUseGeneratedEnums()
        {
            foreach (var op in TextureGraphCatalogue.Load().Values)
                foreach (var pin in op.Pins.Where(p => p.Type == AgesTexgraphH.AGES_TG_TYPE_ENUM))
                    Assert.IsTrue(DataTypes.PortType(pin).IsEnum, $"{op.Name}.{pin.Key} has no generated enum");
        }

        [Test]
        public void SampleGraphImportsAsATextureGraph()
        {
            var asset = ImportSample();
            Assert.IsNotNull(asset, "the importer made no TextureGraphAsset main object");
            Assert.AreEqual(5, asset.nodes.Count);
            Assert.AreEqual(new[] { "BaseColor", "Normal" }, asset.outputs.Select(o => o.name).OrderBy(n => n).ToArray());
            var normal = asset.outputs.First(o => o.name == "Normal");
            Assert.IsTrue(normal.normalMap);
            Assert.IsFalse(normal.sRGB);
            Assert.AreEqual(8, asset.log2Width);
            Assert.IsNotEmpty(asset.kernels, "the importer should collect the kernels");
            Assert.IsEmpty(TextureGraphValidateAll.Diagnose(asset), "the library reports problems with the sample graph");
        }

        [Test]
        public void ParameterVariableBindsToThePin()
        {
            var asset = ImportSample();
            var parameter = asset.parameters.Single();
            Assert.AreEqual("Bevel", parameter.name);
            Assert.AreEqual(0.1f, parameter.value.x, 1e-6f);
            var bricks = asset.nodes.Single(n => n.op == "ages.tg.bricks");
            var pin = bricks.pins.Single(p => p.key == "bevel");
            Assert.AreEqual(TextureGraphBind.Parameter, pin.bind);
            Assert.AreEqual("Bevel", pin.parameter);
        }

        [Test]
        public void ConnectionsBecomeNodeBindings()
        {
            var asset = ImportSample();
            var blend = asset.nodes.Single(n => n.op == "ages.tg.blend");
            var background = blend.pins.Single(p => p.key == "background");
            var bricks = asset.nodes.Single(n => n.op == "ages.tg.bricks");
            Assert.AreEqual(TextureGraphBind.Node, background.bind);
            Assert.AreEqual(bricks.id, background.source);
            var mode = blend.pins.Single(p => p.key == "mode");
            Assert.AreEqual(3f, mode.value.x);
            var ramp = asset.nodes.Single(n => n.op == "ages.tg.gradient_map").pins.Single(p => p.key == "ramp");
            Assert.IsNotNull(ramp.gradient, "the gradient was lost");
            Assert.AreEqual(3, ramp.gradient.colorKeys.Length);
        }

        [Test]
        public void GraphWithoutOutputsWarns()
        {
            var graph = GraphDatabase.CreateGraph<TextureGraphDocument>(Folder + "/Empty.agtg");
            graph.AddNode(TextureGraphDocumentSample.Op("ages.tg.noise"));
            using var converted = GraphConverter.Convert(graph);
            Assert.IsTrue(converted.diagnostics.Any(d => !d.error && d.message.Contains("no connected Texture Output")));
        }

        [Test]
        public void TwoOutputsWithOneNameIsAnError()
        {
            var graph = GraphDatabase.CreateGraph<TextureGraphDocument>(Folder + "/Twice.agtg");
            var noise = TextureGraphDocumentSample.Op("ages.tg.noise");
            var a = new TextureOutputNode();
            var b = new TextureOutputNode();
            graph.AddNode(noise);
            graph.AddNode(a);
            graph.AddNode(b);
            var from = noise.GetOutputPortByName(OpNode.OutputPort);
            graph.Connect(from, a.GetInputPortByName(TextureOutputNode.InputPort));
            graph.Connect(from, b.GetInputPortByName(TextureOutputNode.InputPort));
            using var converted = GraphConverter.Convert(graph);
            Assert.IsTrue(converted.diagnostics.Any(d => d.error && d.message.Contains("named 'BaseColor'")));
        }

        [Test]
        public void BakeOutputsKeepsTexturesInTheAsset()
        {
            if (!SystemInfo.supportsComputeShaders) Assert.Ignore("no compute shader support");
            ImportSample();
            var importer = (TextureGraphImporter)AssetImporter.GetAtPath(Sample);
            importer.bakeOutputs = true;
            EditorUtility.SetDirty(importer);
            importer.SaveAndReimport();
            importer = (TextureGraphImporter)AssetImporter.GetAtPath(Sample);
            Assert.IsTrue(importer.bakeOutputs, "the bake setting was not kept");
            var textures = AssetDatabase.LoadAllAssetsAtPath(Sample).OfType<Texture2D>().ToDictionary(t => t.name);
            Assert.IsTrue(textures.ContainsKey("BaseColor") && textures.ContainsKey("Normal"), "baked textures: " + string.Join(",", textures.Keys));
            var colour = textures["BaseColor"];
            Assert.AreEqual(256, colour.width);
            var pixels = colour.GetPixels();
            float min = pixels.Min(p => p.r), max = pixels.Max(p => p.r);
            Assert.Greater(max - min, 0.05f, "the bricks should not be a flat colour");
            var normal = textures["Normal"].GetPixels();
            Assert.Greater(normal.Average(p => p.b), 0.5f, "a normal map points mostly up");
        }

        [Test]
        public void RenderingTheImportedGraphMakesPixels()
        {
            if (!SystemInfo.supportsComputeShaders) Assert.Ignore("no compute shader support");
            var asset = ImportSample();
            var baked = TextureGraphBake.Render(asset, out string problem);
            Assert.IsNotNull(baked, problem);
            Assert.AreEqual(2, baked.Count);
            foreach (var b in baked)
            {
                var pixels = b.Texture.GetPixels();
                if (b.Name == "BaseColor") Assert.Greater(pixels.Max(p => p.r) - pixels.Min(p => p.r), 0.05f);
                else Assert.Greater(pixels.Average(p => p.b), 0.5f);
                Object.DestroyImmediate(b.Texture);
            }
        }

        [Test]
        public void TexturePortValueSurvivesSaveAndLoad()
        {
            const string path = Folder + "/Values.agtg";
            var graph = GraphDatabase.CreateGraph<TextureGraphDocument>(path);
            var image = TextureGraphDocumentSample.Op("ages.tg.image");
            graph.AddNode(image);
            var texture = new Texture2D(4, 4) { name = "T" };
            AssetDatabase.CreateAsset(texture, Folder + "/T.asset");
            Assert.IsTrue(image.GetInputPortByName(OpNode.PinPrefix + "image").TrySetValue(texture));
            GraphDatabase.SaveGraph(graph);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            var loaded = GraphDatabase.LoadGraph<TextureGraphDocument>(path);
            var node = loaded.GetNodes().OfType<OpNode>().Single(n => n.OpName == "ages.tg.image");
            Assert.IsTrue(node.GetInputPortByName(OpNode.PinPrefix + "image").TryGetValue(out Texture2D kept));
            Assert.IsNotNull(kept, "the texture set on the port was lost");
            Assert.AreEqual("T", kept.name);
        }

        [Test]
        public void GradientAndCurveTextFormatsRoundTrip()
        {
            Assert.IsTrue(ValueText.TryParseGradient("0:#8C857A 0.2:#732917 1:#B8522E", out var gradient, out _));
            Assert.AreEqual(3, gradient.colorKeys.Length);
            Assert.AreEqual(0.2f, gradient.colorKeys[1].time, 1e-5f);
            Assert.IsTrue(ValueText.TryParseGradient(ValueText.Format(gradient), out var again, out _));
            Assert.AreEqual(3, again.colorKeys.Length);
            Assert.IsFalse(ValueText.TryParseGradient("0:nope", out _, out string error));
            StringAssert.Contains("not a gradient stop", error);
            Assert.IsTrue(ValueText.TryParseCurve("0,0 0.5,0.8 1,1", out var curve, out _));
            Assert.AreEqual(3, curve.length);
            Assert.AreEqual(0.8f, curve.Evaluate(0.5f), 1e-4f);
            Assert.IsFalse(ValueText.TryParseCurve("0,0 0,1", out _, out error));
            StringAssert.Contains("different times", error);
        }

        [Test]
        public void BadGradientTextIsAnErrorOnTheNode()
        {
            var graph = GraphDatabase.CreateGraph<TextureGraphDocument>(Folder + "/Bad.agtg");
            var map = TextureGraphDocumentSample.Op("ages.tg.gradient_map");
            graph.AddNode(map);
            map.GetNodeOptionByName(OpNode.TextPrefix + "ramp").TrySetValue("0:nope");
            using var converted = GraphConverter.Convert(graph);
            Assert.IsTrue(converted.diagnostics.Any(d => d.error && d.node == map && d.message.Contains("not a gradient stop")));
        }

        [Test]
        public void ExistingValidatorStillPasses() => Assert.AreEqual(0, TextureGraphValidation.RunChecks());
    }
}
