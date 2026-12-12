// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Ages.Dialog.EditorTools
{
    static class DialogueMenus
    {
        [MenuItem("GameObject/AGES/Dialogue/Dialogue Runner", false, 10)]
        static void CreateRunner(MenuCommand command) =>
            NewRunner(null, command.context as GameObject, Vector3.zero);

        static GameObject NewRunner(DialogueAsset asset, GameObject parent, Vector3 position)
        {
            var go = new GameObject(asset != null ? asset.name : "Dialogue Runner");
            go.transform.position = position;
            var runner = go.AddComponent<DialogueRunner>();
            runner.asset = asset;
            if (asset != null && asset.entries.Count > 0) runner.entry = asset.entries[0].name;
            if (parent != null) GameObjectUtility.SetParentAndAlign(go, parent);
            Undo.RegisterCreatedObjectUndo(go, "Create Dialogue Runner");
            Selection.activeGameObject = go;
            return go;
        }

        [MenuItem("Tools/AGES/Dialogue/Validate All")]
        static void ValidateAll()
        {
            var assets = AssetDatabase.FindAssets("t:" + nameof(DialogueAsset))
                .Select(g => AssetDatabase.LoadAssetAtPath<DialogueAsset>(AssetDatabase.GUIDToAssetPath(g)))
                .Where(a => a != null).ToList();
            int errors = 0, warnings = 0;
            foreach (var asset in assets)
                foreach (var p in asset.Problems())
                {
                    if (p.error)
                    {
                        errors++;
                        Debug.LogError($"{asset.name}: {p.message}", asset);
                    }
                    else
                    {
                        warnings++;
                        Debug.LogWarning($"{asset.name}: {p.message}", asset);
                    }
                }
            // The fixes are on each asset's inspector.
            Debug.Log($"[ages] {assets.Count} dialogues: {errors} errors, {warnings} warnings");
        }

        // A dialogue dropped into the Scene view becomes a runner there.
        [InitializeOnLoadMethod]
        static void AddDrops() => DragAndDrop.AddDropHandlerV2(OnSceneDrop);

        static DragAndDropVisualMode OnSceneDrop(Object dropUpon, Vector3 worldPosition, Vector2 viewportPosition,
                                                 Transform parentForDraggedObjects, bool perform)
        {
            var asset = DragAndDrop.objectReferences.OfType<DialogueAsset>().FirstOrDefault();
            if (asset == null) return DragAndDropVisualMode.None;
            if (perform)
                NewRunner(asset, parentForDraggedObjects != null ? parentForDraggedObjects.gameObject : null, worldPosition);
            return DragAndDropVisualMode.Copy;
        }
    }
}
