// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Music.EditorTools
{
    internal static class MusicMenus
    {
        [MenuItem("GameObject/AGES/Music/Music Player", false, 10)]
        static void CreatePlayer(MenuCommand command)
        {
            var go = new GameObject("Music Player");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            go.AddComponent<AgesMusicPlayer>();
            go.AddComponent<AgesMusicClock>().player = go.GetComponent<AgesMusicPlayer>();
            Undo.RegisterCreatedObjectUndo(go, "Create Music Player");
            Selection.activeObject = go;
        }

        [MenuItem("GameObject/AGES/Music/Music World", false, 11)]
        static void CreateWorld(MenuCommand command)
        {
            var go = new GameObject("AGES Music World");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            go.AddComponent<AgesMusicWorld>();
            Undo.RegisterCreatedObjectUndo(go, "Create Music World");
            Selection.activeObject = go;
        }

        [MenuItem("Tools/AGES/Music/Validate All")]
        static void ValidateMenu()
        {
            var issues = ValidateProject();
            Debug.Log(issues.Count == 0 ? "AGES music: no problems found." : $"AGES music: {issues.Count} problems found.");
        }

        /// <summary>Checks every song, instrument and pattern in the project; logs each problem.</summary>
        public static List<AgesIssue> ValidateProject()
        {
            var issues = new List<AgesIssue>();
            foreach (var guid in AssetDatabase.FindAssets("t:AgesInstrument"))
                issues.AddRange(InstrumentChecks.Validate(AssetDatabase.LoadAssetAtPath<AgesInstrument>(AssetDatabase.GUIDToAssetPath(guid))));
            foreach (var guid in AssetDatabase.FindAssets("t:AgesPattern"))
                issues.AddRange(PatternChecks.Validate(AssetDatabase.LoadAssetAtPath<AgesPattern>(AssetDatabase.GUIDToAssetPath(guid))));
            foreach (var issue in issues) Debug.LogWarning($"[music] {issue.Message}", issue.Context);
            return issues;
        }
    }
}
