// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Geometry.EditorTools
{
    /// <summary>Commands that need no window.</summary>
    internal static class GeometryMenus
    {
        static string MeshFolder => AgesPaths.Shared("Geometry") + "/Meshes";

        [MenuItem("Tools/AGES/Geometry Processing/Lightmap UVs")]
        static void LightmapUvsCommand() => ApplyToSelection(new UnwrapStep { uvChannel = 1, resolution = 1024, padding = 3 },
                                                             "Lightmap UVs");

        [MenuItem("Tools/AGES/Geometry Processing/Lightmap UVs", true)]
        static bool HasMesh() => MeshTarget.Selected().Count > 0;

        /// <summary>
        /// Runs a step on every selected mesh and puts each result back (undoable); meshes
        /// that can't be replaced get a new asset. Returns how many were changed.
        /// </summary>
        public static int ApplyToSelection(GeometryStep step, string undoName) =>
            Apply(mesh => step.Apply(mesh), undoName);

        public static int Apply(System.Func<AgesMesh, GeometryReport> operation, string undoName)
        {
            var targets = MeshTarget.Selected();
            int changed = 0;
            using (AgesUndo.Group(undoName))
            {
                foreach (var target in targets)
                {
                    using (var mesh = new AgesMesh(MeshOwner.Editor))
                    {
                        if (!mesh.SetMesh(target.Mesh).Log(target.Mesh).Succeeded) continue;
                        if (!operation(mesh).Log(target.Mesh).Succeeded) continue;
                        var result = new Mesh { name = target.Mesh.name };
                        mesh.ToMesh(result);
                        if (!target.Replace(result, undoName, out string problem))
                        {
                            MeshTarget.SaveAsset(result, $"{MeshFolder}/{MeshTarget.Safe(target.Name)}.asset");
                            Debug.Log($"AGES Geometry: {problem} Saved {AssetDatabase.GetAssetPath(result)}.", result);
                        }
                        changed++;
                    }
                }
            }
            if (changed > 0) AssetDatabase.SaveAssets();
            Debug.Log($"AGES Geometry: {undoName} changed {changed} of {targets.Count} mesh(es).");
            return changed;
        }

        [MenuItem("GameObject/AGES/Geometry Processing/Sliceable Cube", false, 10)]
        static void SliceableCube(MenuCommand command)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = "Sliceable Cube";
            go.AddComponent<Rigidbody>();
            go.AddComponent<AgesMeshSource>();
            go.AddComponent<AgesSlicer>();
            Place(go, command);
        }

        [MenuItem("GameObject/AGES/Geometry Processing/Boolean Brush", false, 11)]
        static void BooleanBrush(MenuCommand command)
        {
            var selected = Selection.activeGameObject;
            var go = new GameObject("Boolean Brush");
            var brush = go.AddComponent<AgesBooleanBrush>();
            if (selected != null && selected.TryGetComponent<MeshFilter>(out _))
            {
                brush.target = selected.TryGetComponent<AgesMeshSource>(out var source)
                    ? source : Undo.AddComponent<AgesMeshSource>(selected);
                go.transform.position = selected.transform.position + Vector3.up * 0.5f;
            }
            Undo.RegisterCreatedObjectUndo(go, "Create Boolean Brush");
            Selection.activeGameObject = go;
        }

        static void Place(GameObject go, MenuCommand command)
        {
            StageUtility.PlaceGameObjectInCurrentStage(go);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create " + go.name);
            Selection.activeGameObject = go;
        }

        [MenuItem("CONTEXT/MeshFilter/AGES/Mesh Report")]
        static void Report(MenuCommand command) => MeshReportWindow.Open().SetTarget(command.context);
    }
}
