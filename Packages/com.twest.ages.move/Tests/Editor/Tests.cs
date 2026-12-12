// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch validators. Each prints AGES-PASS / AGES-FAIL lines:
//   Unity -batchmode -nographics -projectPath . -executeMethod Ages.Move.Tests.ValidateAll
using System;
using System.Collections.Generic;
using System.Reflection;
using Ages.EditorKit;
using Ages.Move.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Profiling;

namespace Ages.Move
{
    public static partial class Tests
    {
        static int s_Failures;

        public static void ValidateAll() => Run(All);

        /// <summary>Every validator, without leaving the editor. True when all passed.</summary>
        public static bool RunAll() => Passes(All);

        static void All()
        {
            Defaults();
            Stairs();
            Slopes();
            Platforms();
            AnalogSpeed();
            CrouchTunnel();
            HotSwapMidJump();
            Rounds();
            Convert();
            NoGarbage();
#if AGES_MOVE_NETCODE
            NetLoopback();
#endif
            Audit();
            DebuggerQueries();
        }

        public static void ValidateDefaults() => Run(Defaults);
        public static void ValidateStairs() => Run(Stairs);
        public static void ValidateAnalogSpeed() => Run(AnalogSpeed);
        public static void ValidateSlopes() => Run(Slopes);
        public static void ValidatePlatforms() => Run(Platforms);
        public static void ValidateCrouchTunnel() => Run(CrouchTunnel);
        public static void ValidateHotSwapMidJump() => Run(HotSwapMidJump);
        public static void ReportRounds() => Run(Rounds);
        public static void ValidateConvert() => Run(Convert);
        public static void ValidateNoGarbage() => Run(NoGarbage);
        public static void ValidateEditor() => Run(Audit);
        public static void ValidateDebuggerQueries() => Run(DebuggerQueries);

        static void Run(Action tests)
        {
            bool ok = Passes(tests);
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        static bool Passes(Action tests)
        {
            s_Failures = 0;
            try { tests(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                Check(false, "move.exception", e.Message);
            }
            Debug.Log(s_Failures == 0 ? "AGES-PASS move validators" : $"AGES-FAIL move validators: {s_Failures} failed");
            return s_Failures == 0;
        }

        static void Check(bool ok, string name, string detail)
        {
            if (!ok) s_Failures++;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} {name}: {detail}");
        }

        // ------------------------------------------------------------- settings

        static void Defaults()
        {
            var differences = new List<string>();
            Compare("common", new AgesCommonSettings(), AgesCommonSettings.Defaults(), differences);
            Compare("stance", new AgesStanceSettings(), AgesStanceSettings.Defaults(), differences);
            foreach (var type in new[] { typeof(AgesWalkingModeSettings), typeof(AgesFallingModeSettings),
                typeof(AgesFlyingModeSettings), typeof(AgesNavWalkingModeSettings) })
            {
                var authored = (AgesModeSettings)Activator.CreateInstance(type);
                var native = (AgesModeSettings)Activator.CreateInstance(type);
                native.ResetToDefaults();
                Compare(type.Name, authored, native, differences);
            }
            Check(differences.Count == 0, "move.defaults",
                differences.Count == 0 ? "authoring defaults match settings_default" : string.Join("; ", differences));
        }

        static void Compare(string what, object authored, object native, List<string> differences)
        {
            foreach (var f in authored.GetType().GetFields(BindingFlags.Instance | BindingFlags.Public))
            {
                object a = f.GetValue(authored), b = f.GetValue(native);
                bool same = a is float x ? Mathf.Abs(x - (float)b) <= 1e-3f * Mathf.Max(1f, Mathf.Abs(x))
                    : a is List<string> || Equals(a, b);
                if (!same) differences.Add($"{what}.{f.Name} is {a}, library says {b}");
            }
        }

        // ------------------------------------------------------------- walking

        static void Stairs()
        {
            foreach (var (rise, climbs) in new[] { (0.20f, true), (0.35f, true), (0.45f, false) })
                using (var stage = new Stage())
                {
                    stage.Stairs(2f, rise);
                    var motor = stage.Motor(Vector3.zero);
                    // A quarter-pushed stick: 2 m/s, through the directional input.
                    motor.Move(Vector3.right * 0.25f);
                    stage.Run(200);
                    float feet = Stage.Feet(motor), x = motor.Position.x;
                    bool ok = climbs ? Mathf.Abs(feet - 5 * rise) < 0.05f : feet < 0.05f && x < 2f;
                    Check(ok, $"move.stairs.{rise:F2}", $"{(climbs ? "climbed" : "refused")} expected, feet {feet:F3} m at x {x:F2}");
                }
        }

        static void AnalogSpeed()
        {
            using (var stage = new Stage())
            {
                var motor = stage.Motor(Vector3.zero);
                motor.Move(Vector3.right * 0.5f);
                stage.Run(100);
                float speed = motor.Velocity.magnitude;
                Check(Mathf.Abs(speed - 4f) < 0.05f, "move.analog", $"half stick walks at {speed:F2} m/s of 8");
            }
        }

        static void Slopes()
        {
            foreach (var (degrees, walks) in new[] { (30f, true), (44f, true), (50f, false) })
                using (var stage = new Stage())
                {
                    stage.Ramp(new Vector3(2, 0, 0), degrees);
                    var motor = stage.Motor(Vector3.zero);
                    motor.MoveVelocity(Vector3.right * 2f);
                    stage.Run(150);
                    float feet = Stage.Feet(motor);
                    bool ok = walks ? feet > 1f && motor.IsGrounded : feet < 0.2f;
                    Check(ok, $"move.slopes.{degrees:F0}",
                        $"{(walks ? "walks" : "refuses")} expected, feet {feet:F3} m at x {motor.Position.x:F2}, mode {motor.Mode}");
                }
        }

        static void Platforms()
        {
            Platform("elevator", t => (new Vector3(0, 1.5f * Mathf.Sin(t * 1.2f) + 2f, 0), Quaternion.identity), Vector3.zero);
            Platform("shuttle", t => (new Vector3(3f * Mathf.Sin(t), 2f, 0), Quaternion.identity), Vector3.zero);
            Platform("disc", t => (new Vector3(0, 2f, 0), Quaternion.Euler(0, 45f * t, 0)), new Vector3(1.5f, 0, 0));
        }

        static void Platform(string name, Func<float, (Vector3, Quaternion)> path, Vector3 offset)
        {
            using (var stage = new Stage())
            {
                var (p0, r0) = path(0);
                var platform = stage.Box(name, p0, new Vector3(5, 0.5f, 5), r0);
                stage.Body(platform);
                var motor = stage.Motor(p0 + offset + Vector3.up * 0.25f);
                stage.Run(25); // settle on the floor before it moves
                Vector3 local0 = Local(platform.transform, motor.Position);
                float drift = 0;
                bool grounded = true;
                stage.Run(500, i =>
                {
                    if (i > 0)
                    {
                        drift = Mathf.Max(drift, (Local(platform.transform, motor.Position) - local0).magnitude);
                        grounded &= motor.IsGrounded;
                    }
                    var (p, r) = path((i + 1) * 0.02f);
                    platform.transform.SetPositionAndRotation(p, r);
                });
                drift = Mathf.Max(drift, (Local(platform.transform, motor.Position) - local0).magnitude);
                Check(drift < 0.01f && grounded, $"move.platforms.{name}", $"drift {drift * 100:F3} cm over 10 s, stayed grounded {grounded}");
            }
        }

        static Vector3 Local(Transform platform, Vector3 world) => Quaternion.Inverse(platform.rotation) * (world - platform.position);

        // ------------------------------------------------------------- crouch

        static void CrouchTunnel()
        {
            using (var stage = new Stage())
            {
                // 1.3 m of head room from x = 2 to 5.
                stage.Box("Roof", new Vector3(3.5f, 1.8f, 0), new Vector3(3, 1, 3));
                var standing = stage.Motor(new Vector3(0, 0, 0));
                standing.MoveVelocity(Vector3.right * 2f);
                stage.Run(150);
                Check(standing.Position.x < 2f, "move.crouch.blocked", $"standing character stopped at x {standing.Position.x:F2}");
                stage.World.Remove(standing);
                UnityEngine.Object.DestroyImmediate(standing.gameObject);

                var motor = stage.Motor(Vector3.zero);
                motor.Crouch(true);
                motor.Move(Vector3.right);
                stage.Run(90);
                float inside = motor.Position.x;
                motor.Crouch(false);
                stage.Run(5);
                bool heldDown = motor.IsCrouched && inside > 2.5f && inside < 4.5f;
                Check(heldDown, "move.crouch.held", $"stand-up under the roof at x {inside:F2}: still crouched {motor.IsCrouched}");
                stage.Run(120);
                Check(motor.Position.x > 5.5f && !motor.IsCrouched, "move.crouch.tunnel",
                    $"came out at x {motor.Position.x:F2}, crouched {motor.IsCrouched}");
            }
        }

        // ------------------------------------------------------------- hot swap

        static void HotSwapMidJump()
        {
            var ghost = Jump(-1, out _);
            int apex = 0;
            for (int i = 1; i < ghost.Count; i++)
                if (ghost[i].Item1.y > ghost[apex].Item1.y) apex = i;
            var swapped = Jump(apex, out var record);
            bool ok = record != null && record.Succeeded;
            Check(ok, "move.hotswap.swap", ok ? $"swapped at tick {apex} in {record.HostMilliseconds:F2} ms" : "the swap failed");
            int first = -1;
            for (int i = 0; i < ghost.Count && first < 0; i++)
                if (!Same(ghost[i].Item1, swapped[i].Item1) || !Same(ghost[i].Item2, swapped[i].Item2)) first = i;
            Check(first < 0 && ghost[apex].Item1.y > 1.5f, "move.hotswap.identical",
                first < 0 ? $"{ghost.Count} ticks bit-identical to the ghost, apex y {ghost[apex].Item1.y:F3}"
                    : $"differs at tick {first}: {ghost[first].Item1:F6} vs {swapped[first].Item1:F6}");
        }

        static List<(Vector3, Vector3)> Jump(int swapAt, out SwapRecord record)
        {
            record = null;
            var path = new List<(Vector3, Vector3)>();
            using (var stage = new Stage())
            {
                var motor = stage.Motor(Vector3.zero);
                motor.MoveVelocity(Vector3.right * 3f);
                for (int i = 0; i < 100; i++)
                {
                    if (i == 20) motor.Jump();
                    if (i == swapAt) record = HotSwap.Swap(MoveSystem.Name);
                    stage.World.Step();
                    path.Add((motor.Position, motor.Velocity));
                }
            }
            return path;
        }

        static bool Same(Vector3 a, Vector3 b) =>
            BitConverter.SingleToInt32Bits(a.x) == BitConverter.SingleToInt32Bits(b.x) &&
            BitConverter.SingleToInt32Bits(a.y) == BitConverter.SingleToInt32Bits(b.y) &&
            BitConverter.SingleToInt32Bits(a.z) == BitConverter.SingleToInt32Bits(b.z);

        // ------------------------------------------------------------- rounds

        static void Course(Stage stage, List<AgesCharacterMotor> motors)
        {
            stage.Stairs(4f, 0.2f, z: -3f);
            stage.Stairs(4f, 0.35f, z: 0f);
            stage.Ramp(new Vector3(4, 0, 3), 30f);
            stage.Box("Wall", new Vector3(-6, 1, 0), new Vector3(0.5f, 2, 20));
            for (int i = 0; i < 8; i++)
                motors.Add(stage.Motor(new Vector3(-2f * (i % 2), 0, -6f + 1.7f * i)));
        }

        static void Drive(List<AgesCharacterMotor> motors, int tick)
        {
            for (int i = 0; i < motors.Count; i++)
            {
                float phase = tick * 0.02f * 0.8f + i;
                motors[i].MoveVelocity(new Vector3(Mathf.Cos(phase * 0.7f) * 2.5f + 2f, 0, Mathf.Sin(phase) * 2.5f));
                if ((tick + i * 17) % 90 == 0) motors[i].Jump();
            }
        }

        static void Rounds()
        {
            foreach (var speculation in new[] { AgesSpeculation.PreviousTick, AgesSpeculation.Clear })
                using (var stage = new Stage(speculation: speculation))
                {
                    var motors = new List<AgesCharacterMotor>();
                    Course(stage, motors);
                    stage.Run(500, i => Drive(motors, i));
                    var w = stage.World;
                    Check(w.BudgetExceededTotal == 0 && w.MaxBatches <= w.maxQueryRounds, $"move.rounds.{speculation}",
                        $"host batches per tick mean {w.AverageBatches:F2}, max {w.MaxBatches} of {w.maxQueryRounds}, " +
                        $"{motors.Count} characters, over budget {w.BudgetExceededTotal}");
                }
        }

        // ------------------------------------------------------------- garbage

        static void NoGarbage()
        {
            using (var stage = new Stage())
            {
                var motors = new List<AgesCharacterMotor>();
                for (int i = 0; i < 8; i++) motors.Add(stage.Motor(new Vector3(0, 0, i * 1.5f)));
                stage.Stairs(30f, 0.2f);
                foreach (var m in motors) m.MoveVelocity(Vector3.right * 2f);
                stage.Run(100); // buffers grow to their steady size
                var recorder = Recorder.Get("GC.Alloc");
                recorder.enabled = false;
                recorder.FilterToCurrentThread();
                recorder.enabled = true;
                for (int i = 0; i < 100; i++) stage.World.Step();
                recorder.enabled = false;
                recorder.CollectFromAllThreads();
                Check(recorder.sampleBlockCount == 0, "move.gc",
                    $"{recorder.sampleBlockCount} managed allocations in 100 ticks of 8 characters");
            }
        }

        // ------------------------------------------------------------- convert

        static void Convert()
        {
            foreach (var (rise, climbs) in new[] { (0.28f, true), (0.34f, false) })
                using (var stage = new Stage())
                {
                    stage.Stairs(2f, rise);
                    var motor = Converted(stage);
                    stage.Run(200);
                    float feet = Stage.Feet(motor);
                    Check(climbs ? Mathf.Abs(feet - 5 * rise) < 0.05f : feet < 0.05f, $"move.convert.step.{rise:F2}",
                        $"stepOffset 0.3 {(climbs ? "climbs" : "refuses")} expected, feet {feet:F3} m");
                }
            foreach (var (degrees, walks) in new[] { (38f, true), (44f, false) })
                using (var stage = new Stage())
                {
                    stage.Ramp(new Vector3(2, 0, 0), degrees);
                    var motor = Converted(stage);
                    stage.Run(150);
                    float feet = Stage.Feet(motor);
                    Check(walks ? feet > 1f : feet < 0.2f, $"move.convert.slope.{degrees:F0}",
                        $"slopeLimit 40 {(walks ? "walks" : "refuses")} expected, feet {feet:F3} m");
                }
        }

        static AgesCharacterMotor Converted(Stage stage)
        {
            var go = new GameObject("Old character", typeof(CharacterController));
            go.transform.position = new Vector3(0, 0.02f, 0);
            var controller = go.GetComponent<CharacterController>();
            controller.radius = Stage.Radius;
            controller.height = Stage.Height;
            controller.center = new Vector3(0, Stage.Height * 0.5f, 0);
            controller.stepOffset = 0.3f;
            controller.slopeLimit = 40f;
            var motor = ConvertCharacterController.Convert(controller, saveAsset: false);
            var capsule = go.GetComponent<CapsuleCollider>();
            if (controller.enabled || capsule == null || !Mathf.Approximately(capsule.radius, Stage.Radius) ||
                !Mathf.Approximately(capsule.height, Stage.Height) || motor.movementSet == null)
                Check(false, "move.convert.components", "the converted object is not set up as expected");
            stage.World.Add(motor);
            motor.MoveVelocity(Vector3.right * 2f);
            return motor;
        }

        // ------------------------------------------------------------- editor

        static void Audit()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Check(AgesEditorAudit.Print(MoveSystem.Package), "move.editor.audit", MoveSystem.Package);
            Check(AgesWindowCapture.OpenEachWindow(), "move.editor.windows", "every tool window opens");
        }

        // The Motion Debugger's query list is filled on its first refresh after a tick.
        static void DebuggerQueries()
        {
            const BindingFlags Any = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
            var type = Type.GetType("Ages.Move.EditorTools.MotionDebuggerWindow, Ages.Move.Editor");
            if (type == null)
            {
                Check(false, "move.debugger.queries", "MotionDebuggerWindow not found");
                return;
            }
            using (var stage = new Stage())
            {
                // Worlds join Active only in Play mode; add this one as Play mode would.
                AgesMotionWorld.Active.Add(stage.World);
                var motor = stage.Motor(Vector3.zero);
                motor.MoveVelocity(Vector3.right * 2f);
                for (int i = 0; i < 10; i++) stage.World.Step();
                var window = (EditorWindow)type.GetMethod("Open", BindingFlags.Static | BindingFlags.Public).Invoke(null, null);
                try
                {
                    type.GetMethod("BuildInto", Any).Invoke(window, new object[] { new UnityEngine.UIElements.VisualElement() });
                    stage.World.Step();
                    stage.World.Step();
                    type.GetMethod("OnRefresh", Any).Invoke(window, null);
                    var rows = (System.Collections.IList)type.GetField("_shownRows", Any).GetValue(window);
                    Check(rows.Count > 0, "move.debugger.queries",
                        $"{rows.Count} queries listed for the character on the first refresh");
                }
                finally
                {
                    window.Close();
                    AgesMotionWorld.Active.Remove(stage.World);
                }
            }
        }
    }
}
