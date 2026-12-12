// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// EditMode test for the animation graph package: runs the demo runner's checks (cook, bind, state machine,
// blend space, determinism, cook repeatability, bad-graph rejection) without the video recording.
using NUnit.Framework;
using UnityEngine.TestTools;

namespace Ages.AnimGraph.Demo.Tests
{
    public class AnimGraphDemoTests
    {
        [Test]
        public void DemoRunnerChecksPass()
        {
            // The bad-graph check logs the cooker's error on purpose; the runner counts its own AGES-FAIL results.
            LogAssert.ignoreFailingMessages = true;
            try { Assert.AreEqual(0, AnimGraphDemoRun.RunChecks(), "AGES-FAIL lines in the log"); }
            finally
            {
                LogAssert.ignoreFailingMessages = false;
                // The runner leaves its actors in the open scene; they would re-enable after the next domain reload.
                UnityEditor.SceneManagement.EditorSceneManager.NewScene(UnityEditor.SceneManagement.NewSceneSetup.EmptyScene);
            }
        }
    }
}
