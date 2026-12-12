using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace VirtualGeometry.EditorTools
{
    internal static class VGBuilderMenu
    {
        const string Item = "Assets/AGES/Virtual Geometry/Build From Selected Mesh";

        [MenuItem(Item, true)]
        static bool CanBuild() => SelectedMeshes().Count > 0;

        // Builds into the generated data folder (below the AGES root); the automatic setup finds the same files.
        [MenuItem(Item)]
        static void Build()
        {
            var meshes = SelectedMeshes();
            int task = Progress.Start("Virtual Geometry: build");
            try
            {
                for (int i = 0; i < meshes.Count; i++)
                {
                    Progress.Report(task, (float)i / meshes.Count, meshes[i].name);
                    var asset = VGAuto.EnsureData(meshes[i]);
                    if (asset != null) Debug.Log($"VirtualGeometry: built {VGAuto.DataPath(meshes[i])}");
                }
            }
            finally { Progress.Remove(task); }
        }

        static List<Mesh> SelectedMeshes()
        {
            var result = new List<Mesh>();
            void Add(Mesh m) { if (m != null && AssetDatabase.Contains(m) && !result.Contains(m)) result.Add(m); }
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
