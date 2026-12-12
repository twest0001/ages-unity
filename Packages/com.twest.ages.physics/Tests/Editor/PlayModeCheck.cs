// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Physics.Demo;
using Ages.Physics.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Physics
{
    public static partial class Tests
    {
        const string PlayKey = "Ages.Physics.PlayCheck";
        const string FailedKey = "Ages.Physics.EarlierFailure";

        /// <summary>Enters Play mode and checks that the PlayerLoop steps the world. Run without -quit.</summary>
        public static void ValidatePlayMode()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            PhysicsSampleScenes.Populate(AgesDemoScenario.Stacking).ballAt = 3;
            SessionState.SetBool(PlayKey, true);
            HookPlay();
            EditorApplication.EnterPlaymode();
        }

        // Entering Play mode may or may not reload the domain: hook in both cases.
        [InitializeOnLoadMethod]
        static void HookPlay()
        {
            if (!SessionState.GetBool(PlayKey, false)) return;
            EditorApplication.update -= PlayUpdate;
            EditorApplication.update += PlayUpdate;
        }

        static void PlayUpdate()
        {
            if (!EditorApplication.isPlaying || Time.fixedTime < 4) return;
            EditorApplication.update -= PlayUpdate;
            SessionState.SetBool(PlayKey, false);
            bool ok = Check("phys.playmode", () =>
            {
                var demo = Object.FindAnyObjectByType<AgesPhysicsDemo>();
                Require(demo != null && demo.Built, "the demo did not build");
                var world = demo.World;
                int expected = Mathf.RoundToInt(Time.fixedTime / Time.fixedDeltaTime);
                Require(world.IsBuilt && world.StepCount > expected / 2, $"{world.StepCount} steps in {Time.fixedTime:F1} s");
                var ball = demo.Bodies.FirstOrDefault(b => b != null && b.name == "Pyramid ball");
                Require(ball != null, "the ball was not thrown");
                Require(ball.transform.position.x < 12, $"the ball's transform did not move (x {ball.transform.position.x:F2})");
                var top = demo.Bodies.First(b => b.name == "Tower 11");
                Require(Mathf.Abs(top.transform.position.y - 11.5f) < 0.1f, $"tower top at y {top.transform.position.y:F2}");
                return $"{world.StepCount} steps from the PlayerLoop in {Time.fixedTime:F1} s, transforms follow, " +
                       $"last step {world.LastStepMilliseconds:F2} ms";
            });
            if (Application.isBatchMode) EditorApplication.Exit(ok && !SessionState.GetBool(FailedKey, false) ? 0 : 1);
        }
    }
}
