using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace VirtualGeometry.EditorTools
{
    internal static class VGBuilderMenu
    {
        const string Item = "Assets/Virtual Geometry/Build From Selected Mesh";

        [MenuItem(Item, true)]
        static bool CanBuild() => SelectedMeshes().Count > 0;

        [MenuItem(Item)]
        static void Build()
        {
            var used = new HashSet<string>();
            try
            {
                var meshes = SelectedMeshes();
                for (int i = 0; i < meshes.Count; i++)
                {
                    var mesh = meshes[i];
                    EditorUtility.DisplayProgressBar("Virtual Geometry", mesh.name, (float)i / meshes.Count);
                    string source = AssetDatabase.GetAssetPath(mesh);
                    string dir = source.StartsWith("Assets/") ? Path.GetDirectoryName(source) : "Assets";
                    string name = string.Join("_", (string.IsNullOrEmpty(mesh.name) ? "Mesh" : mesh.name).Split(Path.GetInvalidFileNameChars()));
                    string path = $"{dir}/{name}.vgeo".Replace('\\', '/');
                    for (int n = 1; !used.Add(path); n++) path = $"{dir}/{name}_{n}.vgeo".Replace('\\', '/');
                    VGMeshBuilder.BuildToFile(mesh, path);
                    Debug.Log($"VirtualGeometry: built {path}");
                }
            }
            finally { EditorUtility.ClearProgressBar(); }
        }

        static List<Mesh> SelectedMeshes()
        {
            var result = new List<Mesh>();
            void Add(Mesh m) { if (m != null && !result.Contains(m)) result.Add(m); }
            foreach (var o in Selection.objects)
            {
                if (o is Mesh mesh) Add(mesh);
                else if (o is GameObject go)
                    foreach (var f in go.GetComponentsInChildren<MeshFilter>(true)) Add(f.sharedMesh);
            }
            return result;
        }
    }
}
