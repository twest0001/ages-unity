// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Ages.Audiograph.EditorTools;
using Ages.Audiograph.Tests;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Audiograph.Sample
{
    /// <summary>
    /// Every Unity check of the audio graph in one launch: the package checks, the
    /// hot swap fence order, the sample build, 60 s of playback, then the window
    /// screenshots. Look for
    /// AGES-FAIL in the log; the exit code only covers the screenshot step.
    ///   -force-vulkan -executeMethod Ages.Audiograph.Sample.ValidateEverything.Run
    /// </summary>
    public static class ValidateEverything
    {
        public static void Run()
        {
            if (!OpNodeGenerator.IsCurrent())
            {
                Directory.CreateDirectory("Logs");
                File.WriteAllText("Logs/OpNodes.expected.g.cs", OpNodeGenerator.Generate(OpCatalog.Current));
            }

            try
            {
                int failures = ValidateAll.StaticChecks();
                failures += ValidateHotSwapFence.Check();
                Debug.Log(failures == 0
                    ? "AGES-PASS audiograph package"
                    : $"AGES-FAIL audiograph package | {failures} failed");
            }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL audiograph package | " + e);
            }

            bool built = false;
            try
            {
                BuildAudioGraphSample.Build();
                built = true;
                Debug.Log("AGES-PASS audiograph sample built | " + BuildAudioGraphSample.Scene);
            }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL audiograph sample | " + e);
            }

            if (built)
            {
                SessionState.SetBool(ValidateSample.ThenCaptureKey, true);
                ValidateSample.Run();
            }
            else AgesWindowCapture.CaptureDocs();
        }
    }
}
