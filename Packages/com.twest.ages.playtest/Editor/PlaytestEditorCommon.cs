// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Playtest.Editor
{
    public static class PlaytestActions
    {
        public const string Package = "com.twest.ages.playtest";
        public const string Docs = "https://github.com/twest0001/UnrealSystems2Unity/blob/main/Packages/com.twest.ages.playtest/Documentation~/index.md";

        public static PlaytestKit CreateKit(Transform parent = null)
        {
            var go = new GameObject("Playtest Kit");
            GameObjectUtility.SetParentAndAlign(go, parent != null ? parent.gameObject : null);
            Undo.RegisterCreatedObjectUndo(go, "Create Playtest Kit");
            var kit = Undo.AddComponent<PlaytestKit>(go);
            var player = GameObject.FindWithTag("Player");
            if (player != null) kit.subject = player.transform;
            Selection.activeGameObject = go;
            return kit;
        }

        public static void OpenReports()
        {
            string dir = PlaytestPaths.DataRoot;
            Directory.CreateDirectory(dir);
            EditorUtility.RevealInFinder(dir);
        }
    }

    public sealed class PlaytestSystemSetup : IAgesSystemSetup
    {
        public string Package => PlaytestActions.Package;

        public IEnumerable<AgesSetupStep> Steps() => AgesSetupKit.Of(
            AgesSetupKit.SceneObject("Playtest Kit", "Adds the playtest kit: fps display on F3, bug report on F8, feedback on F7 and the end-of-session survey.", null, nameof(PlaytestKit)));
    }

    public static class PlaytestMenus
    {
        [MenuItem("GameObject/AGES/Playtest Kit/Playtest Kit", false, 10)]
        [AgesPreset(PlaytestActions.Package, "Playtest Kit", "Playtest Kit", Order = 0, Description = "fps display, one-key bug report, feedback button and end-of-session survey.")]
        static void Kit(MenuCommand c) => PlaytestActions.CreateKit((c?.context as GameObject)?.transform);

        [MenuItem("Tools/AGES/Playtest Kit/Open Playtest Data Folder")]
        static void Data() => PlaytestActions.OpenReports();

        [MenuItem("Tools/AGES/Playtest Kit/Build Playtest Builds")]
        static void BuildAll()
        {
            var r = PlaytestBuilder.Build(new PlaytestBuildSpec());
            Debug.Log(r.ok ? "[ages:playtest] built " + r.buildId + " in " + r.folder : "[ages:playtest] build failed: " + r.error);
        }

        [MenuItem("CONTEXT/PlaytestKit/AGES/Save Bug Report Now")]
        static void Bug(MenuCommand c) => ((PlaytestKit)c.context).BeginBugReport("saved from the inspector");

        [MenuItem("CONTEXT/PlaytestKit/AGES/Save Bug Report Now", true)]
        static bool BugValid() => Application.isPlaying;
    }

    [CustomEditor(typeof(PlaytestKit)), CanEditMultipleObjects]
    public sealed class PlaytestKitInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var open = new Button(() => PlaytestWindow.Open()) { text = "Playtest window" };
            open.AddToClassList("ages-primary");
            row.Add(open);
            row.Add(new Button(PlaytestActions.OpenReports) { text = "Open data folder" });
            body.Add(row);
        }

        protected override IEnumerable<AgesIssue> Validate(Object t)
        {
            var kit = (PlaytestKit)t;
            if (kit.subject == null)
            {
                var issue = AgesIssue.Info("No subject is set: reports use the main camera position.", kit);
                var player = GameObject.FindWithTag("Player");
                if (player != null) issue.WithFix("Use the Player object", () => AgesUndo.Modify(kit, "Set playtest subject", () => kit.subject = player.transform));
                yield return issue;
            }
            if (!PlaytestEndpointFile.Load().HasEndpoint)
                yield return AgesIssue.Info("No webhook or receiver is set up yet, so playtest builds keep reports on the tester's PC. Set one in the Playtest window.", kit)
                    .WithFix("Open Playtest window", () => PlaytestWindow.Open());
        }
    }
}
