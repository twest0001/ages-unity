// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Music.Tests
{
    /// <summary>
    /// Every batch check of the music package in one Unity launch:
    ///   -executeMethod Ages.Music.Tests.ValidateAll.Run
    /// Window and screenshot checks run from the capture run (Ages.EditorKit.AgesWindowCapture).
    /// </summary>
    public static class ValidateAll
    {
        public static void Run()
        {
            int failures = ValidateBindings.Check();
            failures += ValidatePlayback.Check();
            failures += ValidateEditor.Check();
            if (!AgesEditorAudit.Print("com.twest.ages.music")) failures++;
            Debug.Log(failures == 0
                ? "AGES-PASS music package"
                : $"AGES-FAIL music package | {failures} failed");
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }
    }
}
