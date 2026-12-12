// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Credits.EditorTools
{
    /// <summary>Inspector for <see cref="CreditsRoll"/>: the fields, plus a fix when no credits text is assigned.</summary>
    [CustomEditor(typeof(CreditsRoll))]
    [CanEditMultipleObjects]
    public sealed class CreditsRollEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var roll = (CreditsRoll)target;
            if (roll.credits != null) yield break;
            yield return AgesIssue.Warning("No credits text is assigned.", roll)
                .WithFix("Use generated credits", () =>
                {
                    string path = LicenceStore.Folder + "/" + CreditsGenerator.InGameName;
                    if (!System.IO.File.Exists(System.IO.Path.Combine(LicenceStore.ProjectRoot, path)))
                        CreditsGenerator.Write(LicenceStore.Load(), LicenceStore.Folder);
                    var text = AssetDatabase.LoadAssetAtPath<TextAsset>(path);
                    if (text == null) return;
                    AgesUndo.Record(roll, "Assign credits");
                    roll.credits = text;
                });
        }
    }

    static class CreditsRollMenu
    {
        [MenuItem("GameObject/AGES/Credits/Credits Roll")]
        static void Create(MenuCommand cmd)
        {
            var go = new GameObject("Credits Roll");
            GameObjectUtility.SetParentAndAlign(go, cmd.context as GameObject);
            var roll = go.AddComponent<CreditsRoll>();
            roll.credits = AssetDatabase.LoadAssetAtPath<TextAsset>(LicenceStore.Folder + "/" + CreditsGenerator.InGameName);
            Undo.RegisterCreatedObjectUndo(go, "Create Credits Roll");
            Selection.activeGameObject = go;
        }
    }
}
