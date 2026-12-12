// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Elements/*.h, Public/MeshSelectors/*.h (node settings, taken
//   through AGES's derived header native/systems/pcg/epic/include/ages/ages_pcg_nodes.h)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// The weighted entry lists of the spawner nodes (UE's mesh selector entries) and the packed attributes.
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Pcg.Editor
{
    [Serializable]
    internal sealed class MeshChoice
    {
        public Mesh mesh;
        [Tooltip("One per submesh; empty uses the pipeline's default material.")]
        public Material[] materials = Array.Empty<Material>();
        [Tooltip("Relative chance of being picked.")]
        [Min(0)] public int weight = 1;
        [Tooltip("Used by the weighted-by-category selector.")]
        public string category = "";
    }

    [Serializable]
    internal sealed class MeshChoices
    {
        public List<MeshChoice> entries = new List<MeshChoice>();
    }

    [Serializable]
    internal sealed class PrefabChoice
    {
        public GameObject prefab;
        [Tooltip("Relative chance of being picked.")]
        [Min(0)] public int weight = 1;
        [Tooltip("Used by the weighted-by-category selector.")]
        public string category = "";
    }

    [Serializable]
    internal sealed class PrefabChoices
    {
        public List<PrefabChoice> entries = new List<PrefabChoice>();
    }

    internal static class SpawnerWrite
    {
        public const string EntriesOption = "entries";
        public const string PackedOption = "packed_attributes";

        public static void DefinePacked(Node.IOptionDefinitionContext context) =>
            context.AddOption<string>(PackedOption).WithDisplayName("Custom floats")
                   .WithTooltip("Attribute selectors written into each instance's custom floats, comma-separated.")
                   .ShowInInspectorOnly().Delayed().Build();

        public static Material DefaultMaterial =>
            GraphicsSettings.currentRenderPipeline != null ? GraphicsSettings.currentRenderPipeline.defaultMaterial : null;

        public static AgesPcgSpawnEntry Entry(GraphCook cook, ulong id, int weight, string category, Bounds bounds) =>
            new AgesPcgSpawnEntry
            {
                asset_id = id,
                weight = weight,
                category = string.IsNullOrEmpty(category) ? AgesPcgH.AGES_PCG_NONE : cook.Builder.Text(category),
                local_bounds = new AgesPcgDbox { min = GraphCook.Dvec(bounds.min), max = GraphCook.Dvec(bounds.max) },
            };

        public static void Finish(GraphCook cook, PcgNode node, List<AgesPcgSpawnEntry> entries, ref AgesPcgSpawnerSettings s)
        {
            if (entries.Count == 0) cook.Warning("The spawner has no entries, so it spawns nothing.");
            else if (entries.All(e => e.weight <= 0)) cook.Warning("Every entry has weight 0, so nothing is spawned.");
            var packed = (node.Get<string>(PackedOption) ?? "").Split(',').Select(t => t.Trim()).Where(t => t.Length > 0).ToArray();
            var offsets = new uint[packed.Length];
            for (int i = 0; i < packed.Length; i++)
            {
                string error = SelectorSyntax.Error(packed[i]);
                if (error != null) cook.Error($"Custom float \"{packed[i]}\": {error}.");
                offsets[i] = cook.Builder.Text(packed[i]);
            }
            s.entries_offset = cook.Builder.Data(entries.ToArray());
            s.entry_count = (uint)entries.Count;
            s.packer_offset = cook.Builder.Data(offsets);
            s.packer_count = (uint)offsets.Length;
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal partial class MeshSpawnerNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context)
        {
            context.AddOption<MeshChoices>(SpawnerWrite.EntriesOption).WithDisplayName("Meshes")
                   .WithDefaultValue(new MeshChoices()).ShowInInspectorOnly().Build();
            SpawnerWrite.DefinePacked(context);
        }

        public MeshChoices Choices => Get<MeshChoices>(SpawnerWrite.EntriesOption) ?? new MeshChoices();

        partial void WriteCustom(GraphCook cook, ref AgesPcgSpawnerSettings s)
        {
            var entries = new List<AgesPcgSpawnEntry>();
            var choices = Choices.entries;
            for (int i = 0; i < choices.Count; i++)
            {
                var c = choices[i];
                if (c == null || c.mesh == null)
                {
                    cook.Error($"Mesh entry {i + 1} has no mesh.");
                    continue;
                }
                var materials = c.materials != null && c.materials.Any(m => m != null)
                    ? c.materials
                    : new[] { SpawnerWrite.DefaultMaterial };
                entries.Add(SpawnerWrite.Entry(cook, cook.Mesh(c.mesh, materials), c.weight, c.category, c.mesh.bounds));
            }
            SpawnerWrite.Finish(cook, this, entries, ref s);
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal partial class PrefabSpawnerNode
    {
        partial void DefineCustomSettings(IOptionDefinitionContext context)
        {
            context.AddOption<PrefabChoices>(SpawnerWrite.EntriesOption).WithDisplayName("Prefabs")
                   .WithDefaultValue(new PrefabChoices()).ShowInInspectorOnly().Build();
            SpawnerWrite.DefinePacked(context);
        }

        public PrefabChoices Choices => Get<PrefabChoices>(SpawnerWrite.EntriesOption) ?? new PrefabChoices();

        partial void WriteCustom(GraphCook cook, ref AgesPcgSpawnerSettings s)
        {
            var entries = new List<AgesPcgSpawnEntry>();
            var choices = Choices.entries;
            for (int i = 0; i < choices.Count; i++)
            {
                var c = choices[i];
                if (c == null || c.prefab == null)
                {
                    cook.Error($"Prefab entry {i + 1} has no prefab.");
                    continue;
                }
                entries.Add(SpawnerWrite.Entry(cook, cook.Prefab(c.prefab), c.weight, c.category, GraphCook.PrefabBounds(c.prefab)));
            }
            SpawnerWrite.Finish(cook, this, entries, ref s);
        }
    }
}
