using System.IO;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace VirtualGeometry.EditorTools
{
    /// <summary>Imports .vgeo: a VGMeshAsset (main object) plus its fallback Mesh.</summary>
    [ScriptedImporter(ImporterVersion, "vgeo")]
    public sealed class VGMeshImporter : ScriptedImporter
    {
        // 2: clusters sorted for culling on import (older .vgeo files need no rebuild, only this reimport).
        const int ImporterVersion = VGMeshFile.Version * 100 + 2;

        public override void OnImportAsset(AssetImportContext ctx)
        {
            var asset = VGMeshFile.Read(ctx.assetPath, out string guid, out long localId);
            asset.SortClustersForCulling();
            asset.name = Path.GetFileNameWithoutExtension(ctx.assetPath);
            asset.fallbackMesh = VGMeshFile.CreateFallbackMesh(asset);
            asset.sourceMesh = FindSourceMesh(ctx, guid, localId);
            string error = asset.Validate();
            if (error != null) ctx.LogImportError($"VirtualGeometry: {ctx.assetPath}: {error}");
            ctx.AddObjectToAsset("asset", asset);
            ctx.AddObjectToAsset("fallback", asset.fallbackMesh);
            ctx.SetMainObject(asset);
        }

        // Optional reference to the mesh the file was built from (project assets only).
        static Mesh FindSourceMesh(AssetImportContext ctx, string guid, long localId)
        {
            if (string.IsNullOrEmpty(guid)) return null;
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (!path.StartsWith("Assets/") && !path.StartsWith("Packages/")) return null;
            ctx.DependsOnArtifact(path);
            foreach (var o in AssetDatabase.LoadAllAssetsAtPath(path))
                if (o is Mesh mesh && AssetDatabase.TryGetGUIDAndLocalFileIdentifier(mesh, out string _, out long id) && id == localId)
                    return mesh;
            return null;
        }
    }
}
