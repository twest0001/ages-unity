// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// Everything that needs a Unity run, in one: the validators, the sample scene,
    /// the shader compile check, the video frames and the window screenshots. A
    /// failed validator is logged (AGES-FAIL) and the rest still runs, so that one
    /// run gives every result.
    /// -executeMethod Ages.Sky.Editor.SkyBatch.Run, without -quit: the screenshot
    /// capture enters Play mode and closes the editor itself.
    /// </summary>
    public static class SkyBatch
    {
        public static void Run()
        {
            try
            {
                AgesSkyValidators.RunChecks();
                SkySampleBuilder.Build();
                // Every kernel for Vulkan and D3D11; ends the run itself when one fails.
                ShaderChecks.RunAll();
                // In Play mode (TAA and histories as in a game), then the window
                // screenshots, which end the editor.
                SkyVideos.RecordThen(AgesWindowCapture.CaptureDocs);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorApplication.Exit(2);
            }
        }
    }
}
