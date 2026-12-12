// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.CharacterSetup.EditorTools
{
    /// <summary>Editor-side helpers: undo-aware setup, saved outfit assets, scene placement.</summary>
    public static class CharacterEditorUtil
    {
        public const string Package = "com.twest.ages.charactersetup";
        public const string System = "Character Setup";
        public const string Docs = "Packages/com.twest.ages.charactersetup/Documentation~/index.md";

        [InitializeOnLoadMethod]
        static void Install() => HumanoidSetup.ComponentAdder = (go, type) => Undo.AddComponent(go, type);

        /// <summary>Runs the one-click setup as one Undo step. Returns what was done and what could not be.</summary>
        public static (List<string> done, List<string> problems) SetUp(GameObject root, HumanoidSetupOptions options = null)
        {
            Install();
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            Undo.RegisterFullObjectHierarchyUndo(root, "Set up character");
            var result = HumanoidSetup.Run(root, options);
            Undo.CollapseUndoOperations(group);
            Undo.SetCurrentGroupName("Set up character");
            if (result.done.Count > 0)
            {
                EditorUtility.SetDirty(root);
                if (root.scene.IsValid()) EditorSceneManager.MarkSceneDirty(root.scene);
            }
            return result;
        }

        /// <summary>Saves a material as an asset under the generated-files folder and returns the saved one.</summary>
        public static Material SaveMaterial(string name, Color colour, Color emission, float smoothness)
        {
            string folder = AgesPaths.Shared(System);
            AgesPaths.Ensure(folder);
            string path = $"{folder}/{name}.mat";
            var existing = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (existing != null) return existing;
            var m = OutfitMaterials.Create(name, colour, emission, smoothness);
            AssetDatabase.CreateAsset(m, path);
            return m;
        }

        /// <summary>The saved hi-vis outfit asset, made on first use.</summary>
        public static CharacterOutfit HiVisOutfit()
        {
            string folder = AgesPaths.Shared(System);
            AgesPaths.Ensure(folder);
            string path = $"{folder}/Hi-vis Crew Outfit.asset";
            var outfit = AssetDatabase.LoadAssetAtPath<CharacterOutfit>(path);
            if (outfit != null) return outfit;
            outfit = ScriptableObject.CreateInstance<CharacterOutfit>();
            OutfitPresets.FillHiVis(outfit, (n, c, e, s) => SaveMaterial(n, c, e, s));
            AssetDatabase.CreateAsset(outfit, path);
            AssetDatabase.SaveAssets();
            return outfit;
        }

        /// <summary>Puts an object in the open scene at the Scene view pivot on the ground, with Undo and selection.</summary>
        public static void Place(GameObject go, string undoName)
        {
            var view = SceneView.lastActiveSceneView;
            if (view != null) go.transform.position = new Vector3(view.pivot.x, 0f, view.pivot.z);
            Undo.RegisterCreatedObjectUndo(go, undoName);
            Selection.activeGameObject = go;
        }

        /// <summary>Saves the in-memory Avatar and materials of a mannequin as assets so the scene keeps them.</summary>
        public static void Persist(GameObject mannequin)
        {
            string folder = AgesPaths.Shared(System);
            AgesPaths.Ensure(folder);
            var animator = mannequin.GetComponent<Animator>();
            if (animator != null && animator.avatar != null && !AssetDatabase.Contains(animator.avatar))
            {
                string path = AgesPaths.Unique(folder, mannequin.name + " Avatar");
                AssetDatabase.CreateAsset(animator.avatar, path);
            }
            var saved = new Dictionary<Material, Material>();
            foreach (var r in mannequin.GetComponentsInChildren<Renderer>(true))
            {
                var mats = r.sharedMaterials;
                for (int i = 0; i < mats.Length; i++)
                {
                    var m = mats[i];
                    if (m == null || AssetDatabase.Contains(m)) continue;
                    if (!saved.TryGetValue(m, out var s))
                    {
                        AssetDatabase.CreateAsset(m, AgesPaths.Unique(folder, m.name, "mat"));
                        saved[m] = s = m;
                    }
                    mats[i] = s;
                }
                r.sharedMaterials = mats;
            }
            AssetDatabase.SaveAssets();
        }

        /// <summary>A scene object's model asset, or null.</summary>
        public static bool IsModelAsset(GameObject go)
        {
            if (go == null || !EditorUtility.IsPersistent(go)) return false;
            return AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(go)) is ModelImporter;
        }
    }
}
