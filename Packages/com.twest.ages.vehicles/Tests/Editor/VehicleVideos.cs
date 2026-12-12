// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Vehicles.Tests
{
    public static partial class VehicleValidators
    {
        /// <summary>
        /// Renders 1920x1080, 30 fps PNG frames of each scenario on the test track into
        /// $AGES_VIDEO_DIR (default ~/Videos/ages/vehicle/frames)/&lt;scenario&gt;/. Needs
        /// graphics (no -nographics). Encode with:
        /// ffmpeg -framerate 30 -i frame_%05d.png -c:v libx264 -pix_fmt yuv420p name.mp4
        /// </summary>
        public static void RecordVideos()
        {
            bool ok = Videos();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>
        /// The one combined batch run: every check, then videos and screenshots. The
        /// screenshot pass sets the exit code, so read the AGES-PASS/FAIL lines.
        /// </summary>
        public static void RunAllAndRecord()
        {
            Checks();
            RecordVideosAndScreenshots();
        }

        /// <summary>
        /// The videos, then the window screenshots with a sedan to show. Run without
        /// -quit: the screenshot pass exits by itself. It captures every AGES window
        /// into docs/editor-shots; commit only the vehicle ones.
        /// </summary>
        public static void RecordVideosAndScreenshots()
        {
            Videos();
            EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            VehicleTrack.Build();
            Selection.activeGameObject = VehicleRigs.Sedan(Vector3.up * 0.55f, Quaternion.identity, Color.blue).Activate().gameObject;
            AgesWindowCapture.CaptureDocs();
        }

        static bool Videos()
        {
            s_Failures = 0;
            var mode = Physics.simulationMode;
            Physics.simulationMode = SimulationMode.Script;
            try
            {
                // Bumps: suspension travel, then braking.
                Check("video.bumps", () => Record("bumps", 10, new Vector3(12, 0.55f, 5), VehicleRigs.Sedan, (car, t) =>
                {
                    car.Throttle = t < 7 ? 0.35f : 0;
                    car.Brake = t < 7 ? 0 : 1;
                }));
                // Ramp, crest and drop with the 6x6.
                Check("video.ramp", () => Record("ramp", 10, new Vector3(VehicleTrack.RampX, 0.9f, 0), VehicleRigs.Truck,
                    (car, t) => car.Throttle = 0.6f));
                // Slalom onto the low-friction patch: slip and recovery.
                Check("video.ice", () => Record("ice", 10, new Vector3(VehicleTrack.IceX, 0.55f, 0), VehicleRigs.Sedan, (car, t) =>
                {
                    car.Throttle = 0.7f;
                    car.Steering = t > 3 ? Mathf.Sin((t - 3) * 2.2f) * 0.35f : 0;
                }));
                Check("video.glider", () => Record("glider", 16, new Vector3(0, 0.8f, 0), VehicleRigs.Glider, (car, t) =>
                {
                    car.Throttle = 1;
                    car.Pitch = t > 7 && t < 10 ? 0.35f : 0;
                }));
                bool swapped = false;
                Check("video.hotswap", () => Record("hotswap", 8, new Vector3(0, 0.55f, 0), VehicleRigs.Sedan, (car, t) =>
                {
                    car.Throttle = 0.5f;
                    car.Steering = Mathf.Sin(t) * 0.2f;
                    if (swapped || t < 4) return;
                    swapped = true;
                    var result = HotSwap.Swap(VehicleSystem.Name);
                    Require(result != null && result.Succeeded, "the swap failed");
                }));
            }
            finally
            {
                Physics.simulationMode = mode;
            }
            return s_Failures == 0;
        }

        delegate AgesWheeledVehicle Rig(Vector3 position, Quaternion rotation, Color color, VehicleRigs.Persist persist, string name);

        static string Record(string scenario, float seconds, Vector3 start, Rig rig, Action<AgesWheeledVehicle, float> drive)
        {
            const int Width = 1920, Height = 1080, Fps = 30;
            string root = Environment.GetEnvironmentVariable("AGES_VIDEO_DIR") ??
                          Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "Videos", "ages", "vehicle", "frames");
            string folder = Path.Combine(root, scenario);
            Directory.CreateDirectory(folder);

            using var stage = new Stage(track: true);
            var car = stage.Add(rig(start, Quaternion.identity, new Color(0.1f, 0.35f, 0.8f), null, scenario));
            var camera = Object.FindAnyObjectByType<Camera>();
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            var picture = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            var request = new RenderPipeline.StandardRequest { destination = target };
            Require(RenderPipeline.SupportsRenderRequest(camera, request), "the render pipeline does not take a render request");
            int frames = Mathf.RoundToInt(seconds * Fps);
            stage.Step(60);
            try
            {
                for (int f = 0; f < frames; f++)
                {
                    drive(car, f / (float)Fps);
                    stage.Step(2); // 60 Hz physics, 30 fps video
                    foreach (var wheel in car.Wheels) wheel.ApplyPose(1);
                    // Chase camera from behind and to one side.
                    var forward = Vector3.ProjectOnPlane(car.transform.forward, Vector3.up).normalized;
                    var side = Vector3.Cross(Vector3.up, forward);
                    camera.transform.position = car.transform.position - forward * 8 + side * 4 + Vector3.up * 3;
                    camera.transform.LookAt(car.transform.position + Vector3.up * 0.5f);
                    RenderPipeline.SubmitRenderRequest(camera, request);
                    var previous = RenderTexture.active;
                    RenderTexture.active = target;
                    picture.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                    RenderTexture.active = previous;
                    File.WriteAllBytes(Path.Combine(folder, $"frame_{f:D5}.png"), picture.EncodeToPNG());
                }
            }
            finally
            {
                target.Release();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(picture);
            }
            return $"{frames} frames in {folder}";
        }
    }
}
