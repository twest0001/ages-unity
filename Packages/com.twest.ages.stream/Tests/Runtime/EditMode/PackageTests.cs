// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorTools;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Stream.Tests
{
    /// <summary>Acceptance 1 and 7, the config defaults, and the generate wrapper.</summary>
    public class PackageTests
    {
        [Test]
        public void GeneratedStructsMatchTheHeaders()
        {
            string root = SystemPaths.ProjectRoot;
            string log = BindingLayoutCheck.Run("python3", "scripts/gen_bindings.py --check", root, out int code);
            if (!File.Exists(Path.Combine(root, "native/out/gen/layout_dump.c")))
                BindingLayoutCheck.Run("python3", "scripts/gen_bindings.py", root, out _);
            var r = BindingLayoutCheck.Check();
            bool stream = typeof(AgesStreamH).Assembly.GetName().Name == "Ages.Stream.Runtime";
            TestWorld.Log(code == 0 && r.Problems.Count == 0 && stream, "ws-c-1-layout",
                          $"{r.Headers} headers, {r.Structs} structs, {r.Fields} fields, {r.Constants} constants; " +
                          $"gen --check {code} {(code == 0 ? "" : log)} {string.Join("; ", r.Problems)}");
        }

        [Test]
        public void ConfigDefaultsMatchTheLibrary()
        {
            var native = StreamingNative.DefaultConfig();
            var managed = native;
            new StreamingConfig().Apply(ref managed);
            var differences = typeof(AgesStreamConfig).GetFields()
                .Where(f => !Equals(f.GetValue(native), f.GetValue(managed)))
                .Where(f => f.FieldType != typeof(float) || Mathf.Abs((float)f.GetValue(native) - (float)f.GetValue(managed)) > 1e-6f)
                .Select(f => $"{f.Name} {f.GetValue(native)} vs {f.GetValue(managed)}")
                .ToArray();
            TestWorld.Log(differences.Length == 0, "ws-c-config-defaults", differences.Length == 0 ? "same as config_default" : string.Join(", ", differences));
        }

        [Test]
        public unsafe void GenerateAndCook()
        {
            var grids = new[]
            {
                new AgesStreamGridDesc
                {
                    name_id = AgesCore.NameId("Main"), kind = AgesStreamH.AGES_STREAM_GRID_LOOSE, cell_size = 16f,
                    loading_range = 32f, proxy_source_grid = AgesStreamH.AGES_STREAM_NONE,
                },
            };
            var objects = Enumerable.Range(0, 4).Select(i => new AgesStreamGenObject
            {
                id = (ulong)i,
                bounds = new AgesStreamAabb
                {
                    min = new AgesVec3 { x = i * 40, y = 0, z = 0 },
                    max = new AgesVec3 { x = i * 40 + 1, y = 1, z = 1 },
                },
                proxy_layer = AgesStreamH.AGES_STREAM_NONE,
                flags = AgesStreamH.AGES_STREAM_OBJ_SPATIAL,
            }).ToArray();
            var refs = new[] { new AgesStreamGenRef { from = 0, to = 1 } };
            var output = StreamingNative.Generate(new StreamGenerateInput { grids = grids, objects = objects, references = refs });
            var blob = StreamingNative.CookLayout(grids, null, output.layerIndices, output.cells, output.proxies);
            TestWorld.Log(output.cells.Length == 3 && output.objectCells[0] == output.objectCells[1] && output.clusterCount == 3 &&
                          blob.Length > 0, "ws-c-generate",
                          $"4 objects, 1 reference -> {output.clusterCount} clusters, {output.cells.Length} cells, " +
                          $"cooked {blob.Length} bytes");
        }

        [Test]
        public void PackageKeepsItsRules()
        {
            string package = Path.GetFullPath("Packages/" + StreamSystem.Package);
            // Editor/ and Tests/Editor/ belong to the editor track, which checks its own files.
            var files = new[] { "Runtime", "Tests/Runtime" }
                .SelectMany(d => Directory.GetFiles(Path.Combine(package, d), "*.*", SearchOption.AllDirectories))
                .Where(f => f.EndsWith(".cs") || f.EndsWith(".asmdef"))
                .ToList();
            // Split so that this file does not match its own list.
            var banned = new[]
            {
                "Dll" + "Import", "allowScene" + "Activation", "Un" + "real", "World" + "Partition", "World " + "Partition",
                "Data" + "Layer", "Data " + "Layer", "HL" + "OD", "Nan" + "ite", "Lum" + "en", "Meta" + "Human",
                "Nia" + "gara", "State" + "Tree", "Control" + "Rig",
            };
            var hits = new List<string>();
            foreach (var file in files)
            {
                string text = File.ReadAllText(file);
                hits.AddRange(banned.Where(text.Contains).Select(word => $"{Path.GetFileName(file)}: {word}"));
            }
            TestWorld.Log(hits.Count == 0, "ws-c-7-rules",
                          hits.Count == 0 ? $"{files.Count} files: no native imports, no banned names" : string.Join(", ", hits));
        }
    }
}
