// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Materials.Editor
{
    /// <summary>Gives every material asset the id the library knows it by (from its GUID).</summary>
    sealed class AssetIds : AssetPostprocessor
    {
        static uint IdOf(Object asset)
        {
            string guid = AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(asset));
            if (string.IsNullOrEmpty(guid)) return 0;
            uint id = AgesCore.NameId(guid);
            return id <= 1 ? id + 2 : id; // 0 is none, 1 stands for an empty entry
        }

        static void Assign(Object asset)
        {
            uint id = IdOf(asset);
            if (id == 0) return;
            if (asset is AgesMaterialLayer layer && layer.Id != id) layer.SetId(id);
            else if (asset is AgesMaterialBlend blend && blend.Id != id) blend.SetId(id);
            else if (asset is AgesLayeredMaterial material && material.Id != id) material.SetId(id);
            else return;
            EditorUtility.SetDirty(asset);
        }

        /// <summary>Assigns ids to a material and everything it uses.</summary>
        public static void Ensure(AgesLayeredMaterial material, int depth = 0)
        {
            if (material == null || depth > AgesMaterialsH.AGES_MAT_MAX_DEPTH) return;
            Assign(material);
            foreach (var e in material.entries)
            {
                if (e.layer != null) Assign(e.layer);
                if (e.blend != null) Assign(e.blend);
                if (e.subMaterial != null) Ensure(e.subMaterial, depth + 1);
            }
        }

        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            foreach (var path in imported)
            {
                if (!path.EndsWith(".asset")) continue; // materials are .asset files; loading every imported mesh and texture here stalls big imports
                var asset = AssetDatabase.LoadAssetAtPath<ScriptableObject>(path);
                if (asset != null) Assign(asset);
            }
        }
    }
}
