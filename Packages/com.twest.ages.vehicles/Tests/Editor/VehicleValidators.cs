// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Vehicles.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Vehicles.Tests
{
    /// <summary>
    /// The batch checks of DESIGN 9.5 plus the editor kit checks, in edit mode: the world
    /// host is stepped by hand, then Physics.Simulate. One AGES-PASS or AGES-FAIL line each.
    /// -executeMethod Ages.Vehicles.Tests.VehicleValidators.RunAll (checks only), or
    /// .RunAllAndRecord (checks, videos and screenshots in one run; needs graphics).
    /// </summary>
    public static partial class VehicleValidators
    {
        /// <summary>
        /// The same sedan and drive scripts on the native test body at 60 Hz, pinned by
        /// native/systems/vehicle/tests/test_unity_reference.cpp. Change both together.
        /// </summary>
        static class Reference
        {
            public const float ZeroToHundredSeconds = 6.60f;
            public const float BrakingMetres = 30.66f;
            public const float CornerRadiusMetres = 27.32f;
        }

        const float Dt = 1f / 60f;
        static int s_Failures;

        public static void RunAll()
        {
            bool ok = Checks();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        static bool Checks()
        {
            s_Failures = 0;
            var mode = Physics.simulationMode;
            Physics.simulationMode = SimulationMode.Script;
            try
            {
                Check("rest", Rest);
                Check("accelerate", Accelerate);
                Check("brake", Brake);
                Check("corner", Corner);
                Check("gears", Gears);
                Check("hot-swap", HotSwapMidDrive);
                Check("scale", Scale);
                Check("import", Import);
                Check("editor.undo", Undoing);
                if (!AgesEditorAudit.Print(VehicleSystem.Package)) s_Failures++;
                if (!AgesWindowCapture.OpenEachWindow()) s_Failures++;
            }
            finally
            {
                Physics.simulationMode = mode;
            }
            Debug.Log(s_Failures == 0 ? "AGES-PASS vehicle: all checks" : $"AGES-FAIL vehicle: {s_Failures} checks failed");
            return s_Failures == 0;
        }

        sealed class Failed : Exception
        {
            public Failed(string message) : base(message) { }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new Failed(message);
        }

        static void Check(string name, Func<string> test)
        {
            try { Debug.Log($"AGES-PASS vehicle.{name}: {test()}"); }
            catch (Exception e)
            {
                s_Failures++;
                Debug.LogError($"AGES-FAIL vehicle.{name}: {(e is Failed ? e.Message : e.ToString())}");
            }
        }

        // -- stage ---------------------------------------------------------------

        /// <summary>A new empty scene with a flat pad and its own vehicle world.</summary>
        sealed class Stage : IDisposable
        {
            public readonly AgesVehicleWorldHost World;

            /// <summary>A flat pad, or with <paramref name="track"/> the test track with a camera and sun.</summary>
            public Stage(bool track = false)
            {
                var scene = EditorSceneManager.NewScene(track ? NewSceneSetup.DefaultGameObjects : NewSceneSetup.EmptyScene, NewSceneMode.Single);
                if (track) VehicleTrack.Build();
                else
                {
                    var pad = GameObject.CreatePrimitive(PrimitiveType.Cube);
                    pad.name = "Pad";
                    pad.transform.position = new Vector3(0, -0.5f, 0);
                    pad.transform.localScale = new Vector3(4000, 1, 4000);
                }
                World = AgesVehicleWorldHost.For(scene);
                Physics.SyncTransforms();
            }

            public AgesWheeledVehicle Add(AgesWheeledVehicle vehicle)
            {
                vehicle.Activate();
                Physics.SyncTransforms();
                Require(World.Add(vehicle), $"{vehicle.name} was not created");
                return vehicle;
            }

            public AgesWheeledVehicle Sedan(Vector3 position) =>
                Add(VehicleRigs.Sedan(position + Vector3.up * 0.55f, Quaternion.identity, Color.blue));

            public void Step(int steps, Action<float> each = null)
            {
                for (int i = 0; i < steps; i++)
                {
                    World.Step(Dt);
                    Physics.Simulate(Dt);
                    each?.Invoke((i + 1) * Dt);
                }
            }

            /// <summary>Steps until the condition holds; the time it took, or a failure.</summary>
            public float Until(Func<bool> condition, float limit, string what, Action drive = null)
            {
                for (int i = 0; i < limit / Dt; i++)
                {
                    drive?.Invoke();
                    Step(1);
                    if (condition()) return (i + 1) * Dt;
                }
                throw new Failed($"{what} did not happen within {limit:F0} s");
            }

            public void Dispose() => World.Shutdown();
        }

        static string Against(float measured, float reference, string unit)
        {
            Require(reference > 0, $"measured {measured:F2} {unit}; no native reference recorded in VehicleValidators.Reference");
            Require(Mathf.Abs(measured - reference) <= reference * 0.1f, $"{measured:F2} {unit}, reference {reference:F2} {unit} (±10%)");
            return $"{measured:F2} {unit} (reference {reference:F2})";
        }

        // -- checks --------------------------------------------------------------

        static string Rest()
        {
            using var stage = new Stage();
            var car = stage.Sedan(Vector3.zero);
            stage.Step(300);
            float speed = car.Body.linearVelocity.magnitude;
            Require(speed < 0.01f, $"speed {speed:F3} m/s after 5 s");
            var model = VehicleModel.Of(car);
            float worst = 0;
            foreach (var wheel in model.Wheels)
            {
                // Compression from full drop.
                float sag = wheel.Component.SuspensionOffset + wheel.Setup.maxDrop;
                Require(wheel.Component.IsGrounded, $"{wheel.Component.name} is not on the ground");
                worst = Mathf.Max(worst, Mathf.Abs(sag - wheel.Sag) / wheel.Sag);
            }
            Require(worst <= 0.05f, $"static sag is {worst:P1} off m·g/k (limit 5%)");
            stage.Until(() => car.IsAsleep, 10, "sleeping");
            return $"speed {speed:F4} m/s, sag within {worst:P1}, asleep";
        }

        static void ToSpeed(Stage stage, AgesWheeledVehicle car, float kmh)
        {
            stage.Step(60);
            car.Throttle = 1;
            stage.Until(() => car.SpeedKmh >= kmh, 40, $"reaching {kmh:F0} km/h");
        }

        static string Accelerate()
        {
            using var stage = new Stage();
            var car = stage.Sedan(new Vector3(0, 0, -1500));
            stage.Step(60);
            car.Throttle = 1;
            float time = stage.Until(() => car.SpeedKmh >= 100, 40, "reaching 100 km/h");
            return Against(time, Reference.ZeroToHundredSeconds, "s 0-100");
        }

        static string Brake()
        {
            using var stage = new Stage();
            var car = stage.Sedan(new Vector3(0, 0, -1500));
            ToSpeed(stage, car, 100);
            car.Throttle = 0;
            car.Brake = 1;
            var from = car.Body.position;
            stage.Until(() => car.ForwardSpeed < 0.5f, 20, "stopping");
            return Against(Vector3.Distance(from, car.Body.position), Reference.BrakingMetres, "m 100-0");
        }

        static string Corner()
        {
            using var stage = new Stage();
            var car = stage.Sedan(Vector3.zero);
            stage.Step(60);
            void Hold() => car.Throttle = Mathf.Clamp01((10 - car.ForwardSpeed) * 0.5f);
            car.Steering = 0.5f;
            stage.Until(() => car.ForwardSpeed > 9.5f, 20, "reaching 10 m/s", Hold);
            for (int i = 0; i < 480; i++) { Hold(); stage.Step(1); }
            float yaw = Mathf.Abs(car.Body.angularVelocity.y);
            Require(yaw > 0.02f, $"not turning (yaw rate {yaw:F3} rad/s)");
            return Against(car.Body.linearVelocity.magnitude / yaw, Reference.CornerRadiusMetres, "m radius");
        }

        static string Gears()
        {
            using var stage = new Stage();
            var car = stage.Sedan(new Vector3(0, 0, -1500));
            var seen = new List<int>();
            void Note()
            {
                int g = car.CurrentGear;
                if (seen.Count == 0 || seen[seen.Count - 1] != g) seen.Add(g);
            }
            stage.Step(60);
            car.Throttle = 1;
            stage.Until(() => car.CurrentGear >= 3, 40, "third gear", Note);
            Note();
            var up = seen.Where(g => g > 0).Distinct().ToArray();
            Require(up.SequenceEqual(new[] { 1, 2, 3 }), "forward gears were " + string.Join(" ", seen));
            car.Throttle = 0;
            car.Brake = 1;
            stage.Until(() => car.CurrentGear < 0, 30, "auto-reverse", Note);
            return "gears " + string.Join(" ", seen);
        }

        static string HotSwapMidDrive()
        {
            Vector3 Run(bool swap, out double milliseconds)
            {
                milliseconds = 0;
                using var stage = new Stage();
                var car = stage.Sedan(Vector3.zero);
                stage.Step(60);
                car.Throttle = 0.6f;
                car.Steering = 0.2f;
                stage.Step(120);
                if (swap)
                {
                    uint generation = VehicleSystem.Handle.Generation;
                    var result = HotSwap.Swap(VehicleSystem.Name);
                    Require(result != null && result.Succeeded, "the swap failed");
                    Require(VehicleSystem.Handle.Generation != generation, "the generation did not change");
                    milliseconds = result.HostMilliseconds;
                }
                stage.Step(120);
                return car.Body.position;
            }
            var plain = Run(false, out _);
            var swapped = Run(true, out double ms);
            float error = Vector3.Distance(plain, swapped);
            Require(error < 0.01f, $"{error * 100:F2} cm from the run without a swap");
            return $"{error * 100:F3} cm apart after 2 s, swap {ms:F1} ms";
        }

        static string Scale()
        {
            using var stage = new Stage();
            for (int i = 0; i < 64; i++)
            {
                var car = stage.Sedan(new Vector3((i % 8) * 6f, 0, (i / 8) * 9f));
                car.Throttle = 0.4f;
                car.Steering = 0.1f;
            }
            stage.Step(60); // warm up: Burst and allocations
            double total = 0;
            const int Steps = 240;
            stage.Step(Steps, _ => total += stage.World.LastStepMilliseconds);
            double mean = total / Steps;
            Require(mean < 3, $"{mean:F2} ms per step for 64 vehicles (fails above 3 ms)");
            return $"{mean:F2} ms per step for 64 vehicles (target below 1 ms)";
        }

        static string Import()
        {
            using var stage = new Stage();
            var root = new GameObject("WheelCollider Rig");
            root.transform.position = new Vector3(0, 0.75f, 0);
            var body = root.AddComponent<Rigidbody>();
            body.mass = 1400;
            var box = root.AddComponent<BoxCollider>();
            box.center = new Vector3(0, 0.3f, 0);
            box.size = new Vector3(1.7f, 0.5f, 4);
            foreach (var at in new[] { new Vector3(-0.8f, 0, 1.3f), new Vector3(0.8f, 0, 1.3f), new Vector3(-0.8f, 0, -1.3f), new Vector3(0.8f, 0, -1.3f) })
            {
                var go = new GameObject("Wheel " + at);
                go.transform.SetParent(root.transform, false);
                go.transform.localPosition = at;
                var collider = go.AddComponent<WheelCollider>();
                collider.radius = 0.33f;
                collider.suspensionDistance = 0.2f;
                collider.suspensionSpring = new JointSpring { spring = 35000, damper = 4500, targetPosition = 0.5f };
            }
            WheelColliderConverter.Convert(root);
            Require(root.GetComponentsInChildren<WheelCollider>().All(c => !c.enabled), "a WheelCollider is still enabled");
            var car = root.GetComponent<AgesWheeledVehicle>();
            Physics.SyncTransforms();
            Require(stage.World.Add(car), "the converted vehicle was not created");
            Require(car.Wheels.Count == 4, $"{car.Wheels.Count} wheels, expected 4");
            stage.Step(300);
            Require(car.Body.linearVelocity.magnitude < 0.05f, $"speed {car.Body.linearVelocity.magnitude:F3} m/s after 5 s");
            Require(car.Wheels.All(w => w.IsGrounded), "a wheel is off the ground at rest");
            var start = car.Body.position;
            car.Throttle = 0.5f;
            stage.Step(180);
            float moved = car.Body.position.z - start.z;
            Require(moved > 2, $"moved only {moved:F2} m in 3 s at half throttle");
            return $"rests on 4 wheels, drove {moved:F1} m";
        }

        static string Undoing()
        {
            var wheel = ScriptableObject.CreateInstance<WheelSetupAsset>();
            float before = wheel.radius;
            using (AgesUndo.Group("Resize Wheel"))
                AgesUndo.Modify(wheel, "Resize Wheel", () => wheel.radius = before + 0.1f);
            Undo.PerformUndo();
            float after = wheel.radius;
            UnityEngine.Object.DestroyImmediate(wheel);
            Require(Mathf.Approximately(after, before), $"radius {after} after undo, expected {before}");
            return "a setup edit undoes";
        }
    }
}
