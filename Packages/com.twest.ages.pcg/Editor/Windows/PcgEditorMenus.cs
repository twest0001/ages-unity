// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Pcg.Editor
{
    /// <summary>Menu commands of the procedural system (docs/EDITOR-UX.md menu layout).</summary>
    internal static class PcgEditorMenus
    {
        public const string Package = "com.twest.ages.pcg";
        public const string DocsUrl = "docs/systems/pcg/EDITOR.md";

        [MenuItem("Window/AGES/Procedural Graph/Data Inspector", priority = 2200)]
        static void DataInspector() => DataInspectorWindow.Open();

        [MenuItem("Window/AGES/Procedural Graph/Profiler", priority = 2201)]
        static void Profiler() => ProceduralProfilerWindow.Open();

        [MenuItem("Tools/AGES/Procedural Graph/Regenerate All", priority = 2200)]
        public static void RegenerateAll()
        {
            foreach (var generator in GraphDebug.Generators(null).Where(g => g.graph != null)) generator.Regenerate();
        }

        [MenuItem("Tools/AGES/Procedural Graph/Cleanup All", priority = 2201)]
        public static void CleanupAll()
        {
            foreach (var generator in GraphDebug.Generators(null)) generator.Cleanup();
        }

        [MenuItem("Tools/AGES/Procedural Graph/Validate All Graphs", priority = 2202)]
        public static void ValidateAll()
        {
            var paths = AssetDatabase.FindAssets("t:" + nameof(ProceduralGraphAsset))
                                     .Select(AssetDatabase.GUIDToAssetPath).Distinct()
                                     .Where(p => p.EndsWith(".procgraph")).OrderBy(p => p).ToList();
            int errors = 0, warnings = 0;
            foreach (var path in paths)
            {
                AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
                var asset = AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path);
                var report = GraphImportReport.For(asset);
                if (report == null) continue;
                foreach (var d in report.diagnostics)
                {
                    if (d.error) { errors++; Debug.LogError($"{path}: {d.message}", asset); }
                    else { warnings++; Debug.LogWarning($"{path}: {d.message}", asset); }
                }
            }
            Debug.Log($"[ages pcg] validated {paths.Count} graph(s): {errors} error(s), {warnings} warning(s)");
        }

        static T Create<T>(string name, MenuCommand command) where T : Component
        {
            var go = new GameObject(name);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            if (go.transform.parent == null)
            {
                SceneManager.MoveGameObjectToScene(go, SceneManager.GetActiveScene());
                if (SceneView.lastActiveSceneView != null) go.transform.position = SceneView.lastActiveSceneView.pivot;
            }
            var component = go.AddComponent<T>();
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Selection.activeGameObject = go;
            return component;
        }

        /// <summary>A generator in the open scene, running <paramref name="graph"/>.</summary>
        public static ProceduralGenerator CreateGenerator(ProceduralGraphAsset graph, Vector3 position, GameObject parent = null)
        {
            var go = new GameObject(graph != null ? graph.name : "Procedural Generator");
            if (parent != null) go.transform.SetParent(parent.transform);
            go.transform.position = position;
            Undo.RegisterCreatedObjectUndo(go, "Create Procedural Generator");
            var generator = Undo.AddComponent<ProceduralGenerator>(go);
            Undo.RecordObject(generator, "Assign graph");
            generator.graph = graph;
            Selection.activeGameObject = go;
            return generator;
        }

        [MenuItem("GameObject/AGES/Procedural Graph/Generator", priority = 10)]
        static void Generator(MenuCommand c) =>
            Create<ProceduralGenerator>("Procedural Generator", c).graph = Selection.objects.OfType<ProceduralGraphAsset>().FirstOrDefault();

        [MenuItem("GameObject/AGES/Procedural Graph/Volume Source", priority = 11)]
        static void Volume(MenuCommand c) => Create<VolumeSource>("Volume Source", c);

        [MenuItem("GameObject/AGES/Procedural Graph/Spline Source", priority = 12)]
        static void Spline(MenuCommand c) => Create<SplineSource>("Spline Source", c);

        [MenuItem("GameObject/AGES/Procedural Graph/Point Set Source", priority = 13)]
        static void PointSet(MenuCommand c) => Create<PointSetSource>("Point Set Source", c);

        [MenuItem("GameObject/AGES/Procedural Graph/Parameter Set Source", priority = 14)]
        static void ParameterSet(MenuCommand c) => Create<ParameterSetSource>("Parameter Set Source", c);

        [MenuItem("GameObject/AGES/Procedural Graph/Generation Source", priority = 15)]
        static void Source(MenuCommand c) => Create<GenerationSource>("Generation Source", c);

        [AgesTool(Package, "Validate All Graphs", Order = 20)]
        static void ValidateTool() => ValidateAll();

        [AgesTool(Package, "Regenerate All", Order = 21)]
        static void RegenerateTool() => RegenerateAll();
    }

    /// <summary>Dragging a procedural graph into the Scene or Hierarchy creates a generator.</summary>
    internal static class GraphDragAndDrop
    {
        [InitializeOnLoadMethod]
        static void Hook()
        {
            DragAndDrop.AddDropHandlerV2((DragAndDrop.SceneDropHandler)Scene);
            DragAndDrop.AddDropHandlerV2((DragAndDrop.HierarchyDropHandlerV2)Hierarchy);
        }

        static ProceduralGraphAsset Dragged() => DragAndDrop.objectReferences.OfType<ProceduralGraphAsset>().FirstOrDefault();

        static DragAndDropVisualMode Scene(Object dropUpon, Vector3 worldPosition, Vector2 viewportPosition,
                                           Transform parent, bool perform)
        {
            var graph = Dragged();
            if (graph == null) return DragAndDropVisualMode.None;
            if (perform)
            {
                DragAndDrop.AcceptDrag();
                CreateGenerator(graph, worldPosition, parent);
            }
            return DragAndDropVisualMode.Copy;
        }

        static DragAndDropVisualMode Hierarchy(EntityId target, HierarchyDropFlags flags, Transform parent, bool perform)
        {
            var graph = Dragged();
            if (graph == null) return DragAndDropVisualMode.None;
            // Dropping onto a generator assigns the graph instead.
            var on = EditorUtility.EntityIdToObject(target) as GameObject;
            var existing = on != null ? on.GetComponent<ProceduralGenerator>() : null;
            if (perform)
            {
                DragAndDrop.AcceptDrag();
                if (existing != null)
                {
                    Undo.RecordObject(existing, "Assign graph");
                    existing.graph = graph;
                }
                else CreateGenerator(graph, Vector3.zero, on?.transform);
            }
            return existing != null ? DragAndDropVisualMode.Link : DragAndDropVisualMode.Copy;
        }

        static void CreateGenerator(ProceduralGraphAsset graph, Vector3 position, Transform parent) =>
            PcgEditorMenus.CreateGenerator(graph, position, parent != null ? parent.gameObject : null);
    }
}
