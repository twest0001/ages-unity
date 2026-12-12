// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Clips.Editor
{
    /// <summary>Shared pieces of the clip tools: package name, docs, the scene objects the menus create and the folder commands.</summary>
    public static class ClipsActions
    {
        public const string Package = "com.twest.ages.clips";
        public const string Docs = "https://github.com/twest0001/UnrealSystems2Unity/blob/main/Packages/com.twest.ages.clips/Documentation~/index.md";

        public static ClipRecorder CreateRecorder(Transform parent = null)
        {
            var go = new GameObject("Clip Recorder");
            GameObjectUtility.SetParentAndAlign(go, parent != null ? parent.gameObject : null);
            Undo.RegisterCreatedObjectUndo(go, "Create Clip Recorder");
            var r = Undo.AddComponent<ClipRecorder>(go);
            var player = GameObject.FindWithTag("Player");
            if (player != null) r.subject = player.transform;
            Selection.activeGameObject = go;
            return r;
        }

        public static ReplayCamera CreateReplayCamera(Transform parent = null)
        {
            var go = new GameObject("Replay Camera");
            GameObjectUtility.SetParentAndAlign(go, parent != null ? parent.gameObject : null);
            Undo.RegisterCreatedObjectUndo(go, "Create Replay Camera");
            var cam = Undo.AddComponent<Camera>(go);
            cam.enabled = false;
            var rc = Undo.AddComponent<ReplayCamera>(go);
            rc.cameraToUse = cam;
            Selection.activeGameObject = go;
            return rc;
        }

        public static void OpenFolder(ClipSettings settings)
        {
            string dir = ClipPaths.Folder(settings ?? new ClipSettings());
            Directory.CreateDirectory(dir);
            EditorUtility.RevealInFinder(dir);
        }

        public static string FfmpegStatus(ClipSettings s)
        {
            FfmpegLocator.Forget();
            string path = FfmpegLocator.Resolve(s.ffmpegPath);
            return path ?? "not found";
        }
    }

    /// <summary>What the Hub's Set up button does for the clip tools: a recorder and a replay camera in the open scene.</summary>
    public sealed class ClipsSystemSetup : IAgesSystemSetup
    {
        public string Package => ClipsActions.Package;

        public IEnumerable<AgesSetupStep> Steps() => AgesSetupKit.Of(
            AgesSetupKit.SceneObject("Clip Recorder", "Adds a clip recorder: the last 30 seconds are kept and F9 saves a clip.", null, nameof(ClipRecorder)),
            AgesSetupKit.SceneObject("Replay Camera", "Adds a replay camera: F10 turns on a free camera or a camera that follows an object.", go =>
            {
                var cam = go.GetComponent<Camera>(); if (cam != null) cam.enabled = false;
            }, nameof(ReplayCamera), nameof(Camera)));
    }

    public static class ClipsMenus
    {
        [MenuItem("GameObject/AGES/Clips/Clip Recorder", false, 10)]
        [AgesPreset(ClipsActions.Package, "Clips", "Clip Recorder", Order = 0, Description = "Keeps the last 30 seconds and saves a clip on F9, horizontal and vertical.")]
        static void Recorder(MenuCommand c) => ClipsActions.CreateRecorder((c?.context as GameObject)?.transform);

        [MenuItem("GameObject/AGES/Clips/Replay Camera", false, 11)]
        [AgesPreset(ClipsActions.Package, "Clips", "Replay Camera", Order = 1, Description = "A free camera and a follow camera on F10, with replay controls when AGES Replay is installed.")]
        static void ReplayCam(MenuCommand c) => ClipsActions.CreateReplayCamera((c?.context as GameObject)?.transform);

        [MenuItem("Tools/AGES/Clips/Open Clips Folder")]
        static void Folder() => ClipsActions.OpenFolder(Object.FindAnyObjectByType<ClipRecorder>()?.settings);

        [MenuItem("CONTEXT/ClipRecorder/AGES/Save Clip Now")]
        static void SaveNow(MenuCommand c) { if (Application.isPlaying) ((ClipRecorder)c.context).SaveClip(); }

        [MenuItem("CONTEXT/ClipRecorder/AGES/Save Clip Now", true)]
        static bool SaveNowValid() => Application.isPlaying;
    }
}
