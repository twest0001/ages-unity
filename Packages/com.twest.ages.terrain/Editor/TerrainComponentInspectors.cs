// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Terrain.Editor
{
    /// <summary>Physics collision for a terrain component.</summary>
    [CustomEditor(typeof(AgesTerrainCollider)), CanEditMultipleObjects]
    public sealed class AgesTerrainColliderInspector : AgesInspector { }

    /// <summary>Draws a terrain asset in the scene.</summary>
    [CustomEditor(typeof(AgesTerrainComponent)), CanEditMultipleObjects]
    public sealed class AgesTerrainComponentInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesTerrainComponent)target;
            var so = new SerializedObject(c);
            if (!so.FindProperty("asset").objectReferenceValue) yield return AgesIssue.Error("No terrain asset assigned.", c).At("asset")
                .WithFix("Create flat terrain", () => AgesFixes.Assign(c, "asset", TerrainMenus.CreateFlatAsset()));
        }
    }

    /// <summary>Plants scattered over the terrain.</summary>
    [CustomEditor(typeof(AgesTerrainFoliage)), CanEditMultipleObjects]
    public sealed class AgesTerrainFoliageInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var f = (AgesTerrainFoliage)target;
            for (int i = 0; i < f.types.Count; i++)
                if (!f.types[i].mesh) yield return AgesIssue.Warning($"Plant type {i} has no mesh: assign a mesh, or remove the type.", f).At("types");
        }
    }

    /// <summary>Grass varieties painted on the terrain.</summary>
    [CustomEditor(typeof(AgesTerrainGrass)), CanEditMultipleObjects]
    public sealed class AgesTerrainGrassInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var g = (AgesTerrainGrass)target;
            for (int i = 0; i < g.varieties.Count; i++)
                if (!g.varieties[i].mesh) yield return AgesIssue.Warning($"Grass variety {i} has no mesh: assign a mesh, or remove the variety.", g).At("varieties");
        }
    }
}
