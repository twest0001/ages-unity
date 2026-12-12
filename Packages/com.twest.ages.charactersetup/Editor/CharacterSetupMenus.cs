// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.CharacterSetup.EditorTools
{
    /// <summary>Menu commands and presets of the package.</summary>
    public static class CharacterSetupMenus
    {
        const string P = CharacterEditorUtil.Package;

        [MenuItem("GameObject/AGES/Character Setup/Set Up Selected Character", false, 10)]
        [MenuItem("Tools/AGES/Character Setup/Set Up Selected Characters", false, 10)]
        static void SetUpSelected()
        {
            foreach (var go in Selection.gameObjects)
            {
                if (EditorUtility.IsPersistent(go)) continue;
                var (done, problems) = CharacterEditorUtil.SetUp(go);
                foreach (var p in problems) Debug.LogWarning($"[ages:charactersetup] {go.name}: {p}", go);
                if (done.Count > 0) Debug.Log($"[ages:charactersetup] {go.name}: set up {string.Join(", ", done)}.", go);
            }
        }

        [MenuItem("GameObject/AGES/Character Setup/Set Up Selected Character", true)]
        [MenuItem("Tools/AGES/Character Setup/Set Up Selected Characters", true)]
        static bool CanSetUpSelected() => Selection.gameObjects.Length > 0 && !EditorUtility.IsPersistent(Selection.activeGameObject);

        [MenuItem("CONTEXT/Animator/AGES/Set Up Humanoid Character")]
        static void ContextSetUp(MenuCommand command)
        {
            if (command.context is Component c) CharacterEditorUtil.SetUp(c.gameObject);
        }

        [MenuItem("GameObject/AGES/Character Setup/Mannequin", false, 20)]
        [AgesPreset(P, "Character Setup", "Mannequin", Order = 0, Description = "A humanoid stand-in with a ragdoll, wind and outfit swapper already set up. Press Play and use the Character Ragdoll buttons.")]
        public static GameObject Mannequin() => CreateMannequin("Mannequin", false);

        [MenuItem("GameObject/AGES/Character Setup/Hi-vis Mannequin", false, 21)]
        [AgesPreset(P, "Character Setup", "Hi-vis Mannequin", Order = 1, Description = "The mannequin wearing a hi-vis vest and hard hat from the hi-vis crew outfit.")]
        public static GameObject HiVisMannequin() => CreateMannequin("Hi-vis Mannequin", true);

        static GameObject CreateMannequin(string name, bool hiVis)
        {
            var go = CharacterMannequin.Create(name);
            CharacterEditorUtil.Persist(go);
            CharacterEditorUtil.Place(go, "Add " + name);
            var options = new HumanoidSetupOptions();
            if (hiVis) options.outfit = CharacterEditorUtil.HiVisOutfit();
            CharacterEditorUtil.SetUp(go, options);
            if (hiVis) go.GetComponent<OutfitSwapper>().Apply();
            EditorUtility.SetDirty(go);
            Selection.activeGameObject = go;
            return go;
        }
    }
}
