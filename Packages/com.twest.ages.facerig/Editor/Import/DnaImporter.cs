// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Imports binary .dna face rig files (versions 2.1 to 2.8): the cooked rig is the
// main object; the head (skeleton, skinned meshes, Face Rig component) is a sub-asset.
using System;
using System.IO;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Facerig.EditorTools
{
    [ScriptedImporter(1, "dna")]
    [HelpURL("Packages/com.twest.ages.facerig/Documentation~/index.md")]
    public sealed class DnaImporter : ScriptedImporter
    {
        [Tooltip("What of the file the rig keeps: levels of detail, and whether bones, blend shapes and wrinkle maps are driven.")]
        public DnaCookOptions cook;
        [Tooltip("Build a head from the file's meshes. None keeps the rig only, to drive a head imported from a model file.")]
        public DnaMeshImport meshes = DnaMeshImport.FirstLod;
        [Tooltip("Give the meshes the file's blend shapes (large: a full face has several hundred).")]
        public bool blendShapes = true;
        [Tooltip("Material for the head's renderers. Empty uses the render pipeline's default material.")]
        public Material material;

        public override void OnImportAsset(AssetImportContext ctx)
        {
            var rig = ScriptableObject.CreateInstance<FaceRigAsset>();
            rig.name = Path.GetFileNameWithoutExtension(ctx.assetPath);
            byte[] bytes = null;
            try
            {
                bytes = File.ReadAllBytes(ctx.assetPath);
                rig.SetBlob(FaceRigDna.Cook(bytes, cook));
                rig.importError = "";
            }
            catch (Exception e)
            {
                rig.importError = e.Message;
                ctx.LogImportError($"{ctx.assetPath}: {e.Message}");
            }
            ctx.AddObjectToAsset("rig", rig);
            ctx.SetMainObject(rig);
            if (!rig.IsCooked || meshes == DnaMeshImport.None) return;

            try
            {
                var built = DnaHeadBuilder.Build(rig.name + " Head", bytes, rig, cook, meshes, blendShapes, material != null ? material : DefaultMaterial());
                foreach (var note in built.notes) ctx.LogImportWarning($"{ctx.assetPath}: {note}");
                for (int i = 0; i < built.meshes.Count; i++) ctx.AddObjectToAsset($"mesh{i}:{built.meshes[i].name}", built.meshes[i]);
                ctx.AddObjectToAsset("head", built.root);
            }
            catch (Exception e)
            {
                ctx.LogImportWarning($"{ctx.assetPath}: the rig imported but its meshes did not: {e.Message}");
            }
        }

        static Material DefaultMaterial()
        {
            var pipeline = GraphicsSettings.currentRenderPipeline;
            if (pipeline != null && pipeline.defaultMaterial != null) return pipeline.defaultMaterial;
            return AssetDatabase.GetBuiltinExtraResource<Material>("Default-Material.mat");
        }
    }
}
