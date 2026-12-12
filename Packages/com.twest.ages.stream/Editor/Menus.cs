// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Stream.Editor
{
    /// <summary>GameObject creation, validation of everything, and dropping layers onto objects.</summary>
    internal static class StreamingMenus
    {
        [MenuItem("GameObject/AGES/World Streaming/Streaming World", false, 10)]
        static void CreateWorld(MenuCommand command)
        {
            var go = Create("Streaming World", command);
            var world = go.AddComponent<StreamingWorld>();
            world.layout = Selection.objects.OfType<StreamingLayout>().FirstOrDefault();
            Selection.activeGameObject = go;
        }

        [MenuItem("GameObject/AGES/World Streaming/Streaming Source", false, 11)]
        static void CreateSource(MenuCommand command)
        {
            // On a selected object (a camera, a player), else on a new one.
            var target = command.context as GameObject ?? Selection.activeGameObject;
            if (target != null && target.scene.IsValid() && !target.TryGetComponent<StreamingSource>(out _))
            {
                Undo.AddComponent<StreamingSource>(target);
                return;
            }
            var go = Create("Streaming Source", command);
            go.AddComponent<StreamingSource>();
            Selection.activeGameObject = go;
        }

        static GameObject Create(string name, MenuCommand command)
        {
            var go = new GameObject(name);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            return go;
        }

        public static List<AgesIssue> ValidateEverything()
        {
            var issues = new List<AgesIssue>();
            foreach (var s in Assets<StreamingSettings>()) issues.AddRange(StreamingValidation.Settings(s));
            foreach (var l in Assets<StreamLayer>()) issues.AddRange(StreamingValidation.Layer(l));
            foreach (var c in Object.FindObjectsByType<StreamLayerMember>(FindObjectsInactive.Include))
                issues.AddRange(StreamingValidation.Component(c));
            foreach (var c in Object.FindObjectsByType<StreamGridOverride>(FindObjectsInactive.Include))
                issues.AddRange(StreamingValidation.Component(c));
            return issues;
        }

        static IEnumerable<T> Assets<T>() where T : Object =>
            AssetDatabase.FindAssets("t:" + typeof(T).Name, new[] { "Assets" })
                .Select(g => AssetDatabase.LoadAssetAtPath<T>(AssetDatabase.GUIDToAssetPath(g))).Where(a => a != null);

        [MenuItem("Tools/AGES/World Streaming/Validate All")]
        static void ValidateAll()
        {
            var issues = ValidateEverything();
            var window = SceneSplitterWindow.Open(-1);
            window.ShowIssues(issues);
            window.ShowNotification(new GUIContent(issues.Count == 0 ? "No issues" : $"{issues.Count} issue(s)"));
        }
    }

    /// <summary>Drop a Stream Layer on an object in the Scene or Hierarchy to add it to the layer.</summary>
    [InitializeOnLoad]
    internal static class LayerDropHandler
    {
        static LayerDropHandler()
        {
            DragAndDrop.AddDropHandlerV2(Scene);
            DragAndDrop.AddDropHandlerV2(Hierarchy);
        }

        static DragAndDropVisualMode Scene(Object dropUpon, Vector3 worldPosition, Vector2 viewportPosition,
                                           Transform parentForDraggedObjects, bool perform) =>
            Drop(dropUpon as GameObject, perform);

        static DragAndDropVisualMode Hierarchy(EntityId dropTargetEntityId, HierarchyDropFlags dropMode,
                                               Transform parentForDraggedObjects, bool perform) =>
            Drop(EditorUtility.EntityIdToObject(dropTargetEntityId) as GameObject, perform);

        static DragAndDropVisualMode Drop(GameObject target, bool perform)
        {
            var layers = DragAndDrop.objectReferences.OfType<StreamLayer>().ToList();
            if (layers.Count == 0 || target == null) return DragAndDropVisualMode.None;
            if (!perform) return DragAndDropVisualMode.Link;
            // The whole selection when the drop lands on part of it.
            var targets = Selection.gameObjects.Contains(target) ? Selection.gameObjects : new[] { target };
            using (AgesUndo.Group("Add To Layer"))
                foreach (var go in targets) Add(go, layers);
            DragAndDrop.AcceptDrag();
            return DragAndDropVisualMode.Link;
        }

        internal static void Add(GameObject go, IReadOnlyList<StreamLayer> layers)
        {
            if (!go.TryGetComponent<StreamLayerMember>(out var member)) member = Undo.AddComponent<StreamLayerMember>(go);
            Undo.RecordObject(member, "Add To Layer");
            foreach (var l in layers)
                if (!member.layers.Contains(l)) member.layers.Add(l);
            AgesUndo.Changed(member);
        }
    }

    /// <summary>The package's icons are UI textures: no mipmaps, no compression.</summary>
    internal sealed class IconImport : AssetPostprocessor
    {
        void OnPreprocessTexture()
        {
            if (!assetPath.StartsWith("Packages/com.twest.ages.stream/Editor/Icons/")) return;
            var importer = (TextureImporter)assetImporter;
            importer.textureType = TextureImporterType.GUI;
            importer.mipmapEnabled = false;
            importer.alphaIsTransparency = true;
            importer.textureCompression = TextureImporterCompression.Uncompressed;
        }
    }
}
