// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Ages.CharacterSetup.EditorTools
{
    /// <summary>
    /// Sets up a model for humanoid animation: Humanoid rig with an Avatar built from the model, so animations retarget
    /// to it from any other humanoid. Also available as an optional automatic step for new models.
    /// </summary>
    public static class ModelImportSetup
    {
        const string AutoKey = "ages.charactersetup.autoHumanoid";

        /// <summary>When on, models imported for the first time are set to Humanoid.</summary>
        public static bool Automatic
        {
            get => EditorPrefs.GetBool(AutoKey, false);
            set => EditorPrefs.SetBool(AutoKey, value);
        }

        public static ModelImporter ImporterAt(string path) => string.IsNullOrEmpty(path) ? null : AssetImporter.GetAtPath(path) as ModelImporter;

        /// <summary>The rig type of a model: "Humanoid", "Generic", "Legacy" or "None".</summary>
        public static string RigOf(string path)
        {
            var i = ImporterAt(path);
            if (i == null) return "None";
            return i.animationType switch
            {
                ModelImporterAnimationType.Human => "Humanoid",
                ModelImporterAnimationType.Generic => "Generic",
                ModelImporterAnimationType.Legacy => "Legacy",
                _ => "None",
            };
        }

        /// <summary>True when the model is Humanoid and its Avatar is valid.</summary>
        public static bool IsHumanoid(string path)
        {
            if (RigOf(path) != "Humanoid") return false;
            var avatar = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Avatar>().FirstOrDefault();
            return avatar != null && avatar.isValid && avatar.isHuman;
        }

        /// <summary>Sets the model to Humanoid with an Avatar from the model and reimports it. Returns an empty string, or why it failed.</summary>
        public static string MakeHumanoid(string path)
        {
            var importer = ImporterAt(path);
            if (importer == null) return "Not a model file.";
            Undo.RecordObject(importer, "Make humanoid");
            importer.animationType = ModelImporterAnimationType.Human;
            importer.avatarSetup = ModelImporterAvatarSetup.CreateFromThisModel;
            importer.optimizeGameObjects = false;
            importer.SaveAndReimport();
            var avatar = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Avatar>().FirstOrDefault();
            if (avatar == null || !avatar.isValid || !avatar.isHuman)
                return "Unity could not map the skeleton to a humanoid. Open the model's Rig tab, press Configure and fix the bone mapping.";
            return string.Empty;
        }

        [MenuItem("Assets/AGES/Character Setup/Make Humanoid", false, 2000)]
        static void MakeSelectedHumanoid()
        {
            foreach (var guid in Selection.assetGUIDs)
            {
                string path = AssetDatabase.GUIDToAssetPath(guid);
                if (ImporterAt(path) == null) continue;
                string problem = MakeHumanoid(path);
                if (problem.Length > 0) Debug.LogWarning($"[ages:charactersetup] {path}: {problem}");
            }
        }

        [MenuItem("Assets/AGES/Character Setup/Make Humanoid", true)]
        static bool CanMakeHumanoid() => Selection.assetGUIDs.Any(g => ImporterAt(AssetDatabase.GUIDToAssetPath(g)) != null);

        [MenuItem("Tools/AGES/Character Setup/Make New Models Humanoid", false, 100)]
        static void ToggleAutomatic() => Automatic = !Automatic;

        [MenuItem("Tools/AGES/Character Setup/Make New Models Humanoid", true)]
        static bool ToggleAutomaticCheck()
        {
            Menu.SetChecked("Tools/AGES/Character Setup/Make New Models Humanoid", Automatic);
            return true;
        }
    }

    /// <summary>With the automatic option on, a model imported for the first time becomes Humanoid.</summary>
    sealed class HumanoidImportPostprocessor : AssetPostprocessor
    {
        void OnPreprocessModel()
        {
            if (!ModelImportSetup.Automatic || !assetImporter.importSettingsMissing) return;
            if (assetImporter is ModelImporter importer && importer.animationType == ModelImporterAnimationType.Generic)
            {
                importer.animationType = ModelImporterAnimationType.Human;
                importer.avatarSetup = ModelImporterAvatarSetup.CreateFromThisModel;
                importer.optimizeGameObjects = false;
            }
        }
    }
}
