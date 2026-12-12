// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Batch validator: Unity -batchmode -executeMethod Ages.Deform.Tests.DeformValidator.Run
// Prints one AGES-PASS / AGES-FAIL / AGES-SKIP line per item.
using System;
using System.Reflection;
using Ages.Deform.Editor;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using G = Ages.Deform.DeformGraphAsset;

namespace Ages.Deform.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class DeformValidator
    {
        const string Folder = "Assets/AgesDeformValidatorTemp";
        static bool s_Failed;

        public static void Run()
        {
            bool ok = RunItems();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>The edit-mode items. The gpu.* and hotswap items need Play mode and
        /// are printed by the Deform sample (Assets/AgesSamples/Deform).</summary>
        public static bool RunItems()
        {
            s_Failed = false;
            AssetDatabase.CreateFolder("Assets", "AgesDeformValidatorTemp");
            try
            {
                Item("bindings.layout", BindingsLayout);
                Item("cook.templates", () => Cook("offset", Offset("float3(0, 1, 0)"), false));
                Item("shaders.compile", () => Cook("skin", Skin(), false));
                Item("shaders.lbs_template", () => Cook("lbs", DeformTemplates.LinearBlendSkin(), false));
                // The check above means nothing unless a broken kernel fails it.
                Item("shaders.broken_fails", () => Cook("broken", Offset("not_declared"), true));
                Item("cook.rejects_bad_graph", Rejects);
            }
            finally { AssetDatabase.DeleteAsset(Folder); }
            foreach (var name in new[] { "editor.audit", "editor.windows", "editor.undo" })
                Debug.Log($"AGES-SKIP {name} (not written yet)");
            return !s_Failed;
        }

        static void Item(string name, Func<bool> test)
        {
            bool ok = false;
            try { ok = test(); }
            catch (Exception e) { Debug.LogException(e); }
            s_Failed |= !ok;
            Debug.Log((ok ? "AGES-PASS " : "AGES-FAIL ") + name);
        }

        static bool BindingsLayout()
        {
            foreach (var (name, type, size) in AgesDeformH.Structs)
            {
                if (size == 0 || UnsafeUtility.SizeOf(type) == size) continue;
                Debug.LogError($"[ages] {name}: C# size {UnsafeUtility.SizeOf(type)}, header {size}");
                return false;
            }
            return true;
        }

        static bool Cook(string name, G graph, bool expectShaderError)
        {
            AssetDatabase.CreateAsset(graph, $"{Folder}/{name}.asset");
            var program = DeformCooker.Cook(graph);
            if (program == null || program.kernels.Length == 0) return false;
            bool all = true;
            foreach (var shader in program.kernels) all &= Compiles(shader);
            return all != expectShaderError;
        }

        // GetComputeShaderMessages can report nothing for a broken kernel, so
        // each one goes through the editor's own variant compiler.
        public static bool Compiles(ComputeShader shader)
        {
            var compile = typeof(ShaderUtil).GetMethod("CompileComputeShaderVariant",
                BindingFlags.Static | BindingFlags.NonPublic);
            if (compile == null) throw new InvalidOperationException("ShaderUtil.CompileComputeShaderVariant is gone");
            foreach (var (device, target) in new[]
            {
                (GraphicsDeviceType.Vulkan, BuildTarget.StandaloneLinux64),
                (GraphicsDeviceType.Direct3D11, BuildTarget.StandaloneWindows64),
            })
            {
                var info = (ShaderData.VariantCompileInfo)compile.Invoke(null,
                    new object[] { shader, 0, new string[0], device, target });
                if (!info.Success || info.ShaderData == null || info.ShaderData.Length == 0) return false;
            }
            return true;
        }

        static bool Rejects()
        {
            var graph = Offset("float3(0, 0, 0)");
            graph.graphs[0].links[0].toPin = "Missing";
            try { return DeformCooker.Cook(graph) == null; }
            catch (InvalidOperationException) { return true; }
        }

        static G.Pin Pin(string name, bool output, G.ValueType type = G.ValueType.Float3) =>
            new G.Pin { name = name, output = output, type = type, domain = "Vertex" };

        static G.Node Interface(string name, G.DataInterface di, params G.Pin[] pins)
        {
            var node = new G.Node { name = name, kind = G.NodeKind.Interface, dataInterface = di };
            node.pins.AddRange(pins);
            return node;
        }

        static G.Node Kernel(string source, params G.Pin[] pins)
        {
            var node = new G.Node { name = "kernel", kind = G.NodeKind.Kernel, source = source, domain = "Vertex" };
            node.pins.AddRange(pins);
            return node;
        }

        static void Link(G graph, string fromNode, string fromPin, string toNode, string toPin) =>
            graph.graphs[0].links.Add(new G.Link { fromNode = fromNode, fromPin = fromPin, toNode = toNode, toPin = toPin });

        static G Offset(string offset)
        {
            var graph = ScriptableObject.CreateInstance<G>();
            var nodes = graph.graphs[0].nodes;
            nodes.Add(Interface("mesh", G.DataInterface.Mesh, Pin("ReadPosition", true)));
            nodes.Add(Kernel($"KERNEL {{ Out(Index, In(Index) + {offset}); }}", Pin("In", false), Pin("Out", true)));
            nodes.Add(Interface("output", G.DataInterface.Output, Pin("WritePosition", false)));
            Link(graph, "mesh", "ReadPosition", "kernel", "In");
            Link(graph, "kernel", "Out", "output", "WritePosition");
            return graph;
        }

        static G Skin()
        {
            var graph = ScriptableObject.CreateInstance<G>();
            var nodes = graph.graphs[0].nodes;
            nodes.Add(Interface("mesh", G.DataInterface.Mesh, Pin("ReadPosition", true)));
            nodes.Add(Interface("skin", G.DataInterface.Skin,
                Pin("ReadWeightedBoneMatrix", true, G.ValueType.Float3x4)));
            nodes.Add(Kernel("KERNEL { Out(Index, mul(Bone(Index), float4(In(Index), 1))); }", Pin("In", false),
                Pin("Bone", false, G.ValueType.Float3x4), Pin("Out", true)));
            nodes.Add(Interface("output", G.DataInterface.Output, Pin("WritePosition", false)));
            Link(graph, "mesh", "ReadPosition", "kernel", "In");
            Link(graph, "skin", "ReadWeightedBoneMatrix", "kernel", "Bone");
            Link(graph, "kernel", "Out", "output", "WritePosition");
            return graph;
        }
    }
}
