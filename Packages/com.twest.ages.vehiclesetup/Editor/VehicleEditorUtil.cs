// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.VehicleSetup.EditorTools
{
    /// <summary>Editor-side helpers: undo-aware setup, saved AGES setup assets, scene placement.</summary>
    public static class VehicleEditorUtil
    {
        public const string Package = "com.twest.ages.vehiclesetup";
        public const string System = "Vehicle Setup";
        public const string Docs = "Packages/com.twest.ages.vehiclesetup/Documentation~/index.md";

        [InitializeOnLoadMethod]
        static void Install() => VehicleSetup.ComponentAdder = (go, type) => Undo.AddComponent(go, type);

        /// <summary>Saves a setup asset under the generated-files folder (an existing one of that name is replaced by the new values).</summary>
        public static ScriptableObject Persist(ScriptableObject asset, string name)
        {
            string folder = AgesPaths.Shared(System);
            AgesPaths.Ensure(folder);
            string path = AgesPaths.Unique(folder, name);
            AssetDatabase.CreateAsset(asset, path);
            return asset;
        }

        /// <summary>Runs the one-click setup as one Undo step, saving the AGES setup assets.</summary>
        public static (List<string> done, List<string> problems) SetUp(GameObject root, VehicleSetupOptions options = null)
        {
            Install();
            options ??= new VehicleSetupOptions();
            options.persist = Persist;
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            Undo.RegisterFullObjectHierarchyUndo(root, "Set up vehicle");
            var result = VehicleSetup.Run(root, options);
            Undo.CollapseUndoOperations(group);
            Undo.SetCurrentGroupName("Set up vehicle");
            if (result.done.Count > 0)
            {
                AssetDatabase.SaveAssets();
                EditorUtility.SetDirty(root);
                if (root.scene.IsValid()) EditorSceneManager.MarkSceneDirty(root.scene);
            }
            return result;
        }

        /// <summary>Puts an object in the open scene at the Scene view pivot on the ground, with Undo and selection.</summary>
        public static void Place(GameObject go, string undoName)
        {
            var view = SceneView.lastActiveSceneView;
            if (view != null) go.transform.position = new Vector3(view.pivot.x, 0f, view.pivot.z);
            Undo.RegisterCreatedObjectUndo(go, undoName);
            Selection.activeGameObject = go;
        }

        /// <summary>Saves the in-memory materials of a mockup as assets so the scene keeps them.</summary>
        public static void PersistMaterials(GameObject go)
        {
            string folder = AgesPaths.Shared(System);
            AgesPaths.Ensure(folder);
            var saved = new Dictionary<Material, Material>();
            foreach (var r in go.GetComponentsInChildren<Renderer>(true))
            {
                var mats = r.sharedMaterials;
                for (int i = 0; i < mats.Length; i++)
                {
                    var m = mats[i];
                    if (m == null || AssetDatabase.Contains(m)) continue;
                    if (!saved.ContainsKey(m))
                    {
                        AssetDatabase.CreateAsset(m, AgesPaths.Unique(folder, m.name, "mat"));
                        saved[m] = m;
                    }
                }
            }
            AssetDatabase.SaveAssets();
        }

        public static bool IsModelAsset(GameObject go) =>
            go != null && EditorUtility.IsPersistent(go) && AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(go)) is ModelImporter;
    }
}
