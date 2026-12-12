// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using Ages.Vehicles.EditorTools;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Vehicles.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static partial class VehicleValidators
    {
        /// <summary>
        /// The checks, the default-gearbox checks and the demo drive in one batch run.
        /// Frames (JPG), the HUD (hud.ass) and stills.txt go to $AGES_VIDEO_DIR. Needs graphics.
        /// </summary>
        public static void RunAllAndDemo()
        {
            bool ok = Checks();
            var mode = Physics.simulationMode;
            Physics.simulationMode = SimulationMode.Script;
            s_Failures = 0;
            try
            {
                Check("defaults.shift-up", DefaultShift);
                Check("defaults.unreachable-shift-warns", UnreachableShift);
                Check("demo", Demo);
            }
            finally
            {
                Physics.simulationMode = mode;
            }
            if (Application.isBatchMode) EditorApplication.Exit(ok && s_Failures == 0 ? 0 : 1);
        }

        /// <summary>An untouched engine and gearbox must leave first gear.</summary>
        static string DefaultShift()
        {
            using var stage = new Stage();
            var car = stage.Add(VehicleRigs.Sedan(new Vector3(0, 0.55f, -1500), Quaternion.identity, Color.blue, (asset, name) =>
                asset is TransmissionSetupAsset ? ScriptableObject.CreateInstance<TransmissionSetupAsset>()
                : asset is EngineSetupAsset ? ScriptableObject.CreateInstance<EngineSetupAsset>() : asset));
            float upShift = ScriptableObject.CreateInstance<TransmissionSetupAsset>().changeUpRpm;
            Require(upShift == 4000, $"default shift-up is {upShift:F0} rpm, expected 4000");
            stage.Step(60);
            car.Throttle = 1;
            float time = stage.Until(() => car.CurrentGear >= 2, 40, "second gear with the default gearbox");
            return $"second gear after {time:F2} s";
        }

        static string UnreachableShift()
        {
            var engine = ScriptableObject.CreateInstance<EngineSetupAsset>();
            var box = ScriptableObject.CreateInstance<TransmissionSetupAsset>();
            Require(!VehicleValidation.Transmission(box, engine).Any(), "the default gearbox raises an issue");
            box.changeUpRpm = engine.maxRpm;
            Require(VehicleValidation.Transmission(box, engine).Any(), "a shift point at max RPM is not flagged");
            return "a shift point at max RPM is flagged";
        }

        // -- demo drive ------------------------------------------------------------

        struct PathPoint
        {
            public Vector3 p;
            public float speed;
            public string phase;
        }

        const float BumpFrom = 214, BumpTo = 258, TurnFrom = 268, TurnRadius = 22;

        static List<PathPoint> DemoPath()
        {
            var path = new List<PathPoint>();
            const float Spacing = 0.5f;
            for (float z = 0; z < TurnFrom; z += Spacing)
            {
                // Full throttle, then brake at about 5 m/s^2 down to the bump speed.
                float speed = Mathf.Min(30, Mathf.Sqrt(64 + 10 * Mathf.Max(0, 208 - z)));
                string phase = z < 140 ? "accelerating: automatic gear shifts" : z < 208 ? "braking" : "bumps: suspension travel";
                path.Add(new PathPoint { p = new Vector3(0, 0, z), speed = speed, phase = phase });
            }
            for (float a = 0; a < Mathf.PI; a += Spacing / TurnRadius)
                path.Add(new PathPoint
                {
                    p = new Vector3(TurnRadius - TurnRadius * Mathf.Cos(a), 0, TurnFrom + TurnRadius * Mathf.Sin(a)),
                    speed = 11, phase = "180 degree turn"
                });
            for (float d = 0; d < 110; d += Spacing)
            {
                float wave = d < 90 ? Mathf.Min(1, d / 20) * Mathf.Min(1, (90 - d) / 10) : 0;
                path.Add(new PathPoint
                {
                    p = new Vector3(2 * TurnRadius + 4 * wave * Mathf.Sin(d * 2 * Mathf.PI / 40), 0, TurnFrom - d),
                    speed = d < 80 ? 12 : d < 95 ? 6 : 0, phase = d < 80 ? "slalom" : "stopping"
                });
            }
            return path;
        }

        static void DemoScene()
        {
            var asphalt = VehicleBuild.Paint(new Color(0.23f, 0.24f, 0.26f), 0.1f);
            var line = VehicleBuild.Paint(new Color(0.85f, 0.85f, 0.82f), 0.1f);
            var yellow = VehicleBuild.Paint(new Color(0.9f, 0.7f, 0.1f), 0.2f);
            var orange = VehicleBuild.Paint(new Color(0.95f, 0.4f, 0.05f), 0.2f);
            var root = new GameObject("Demo track").transform;
            VehicleBuild.Box("Pad", root, new Vector3(0, -0.5f, 150), Quaternion.identity, new Vector3(400, 1, 600), asphalt);
            for (int z = -40; z <= 400; z += 8)
                foreach (float x in new[] { -6f, 6f, 38f, 50f })
                    VehicleBuild.Box("Mark", root, new Vector3(x, 0.002f, z), Quaternion.identity, new Vector3(0.2f, 0.004f, 3), line, false);

            // Half-buried cylinders, 12 cm proud: one side at a time, then three across both.
            void Bump(float x, float z, float width) =>
                VehicleBuild.Shape(PrimitiveType.Cylinder, "Bump", root, new Vector3(x, -0.06f, z), Quaternion.Euler(0, 0, 90),
                    new Vector3(0.36f, width * 0.5f, 0.36f), yellow);
            int i = 0;
            for (float z = BumpFrom; z < BumpTo - 12; z += 3.3f) Bump(i++ % 2 == 0 ? -0.9f : 0.9f, z, 1.4f);
            for (float z = BumpTo - 10; z <= BumpTo; z += 5f) Bump(0, z, 3.6f);

            void Cone(Vector3 p) => VehicleBuild.Shape(PrimitiveType.Cylinder, "Cone", root, p + Vector3.up * 0.35f,
                Quaternion.identity, new Vector3(0.35f, 0.35f, 0.35f), orange, false);
            for (int k = 0; k <= 12; k++)
            {
                float a = k * Mathf.PI / 12;
                foreach (float r in new[] { TurnRadius - 3.5f, TurnRadius + 3.5f })
                    Cone(new Vector3(TurnRadius - r * Mathf.Cos(a), 0, TurnFrom + r * Mathf.Sin(a)));
            }
            for (float d = 10; d < 90; d += 20) Cone(new Vector3(2 * TurnRadius, 0, TurnFrom - d));
        }

        /// <summary>How fast the demo's chase camera closes on the car's heading, per second.</summary>
        const float ChaseYawDamping = 3;

        /// <summary>
        /// Renders with 4096 four-cascade high soft shadows and SMAA, on copies of the URP asset
        /// and renderer so the project's own stay as they are. Dispose to restore.
        /// </summary>
        sealed class DemoQuality : IDisposable
        {
            readonly RenderPipelineAsset _previous = QualitySettings.renderPipeline;
            readonly bool _async = ShaderUtil.allowAsyncCompilation;
            readonly Object _asset, _renderer;

            public DemoQuality(Light sun, params Camera[] cameras)
            {
                var current = GraphicsSettings.currentRenderPipeline;
                Require(current != null, "the demo needs the Universal Render Pipeline");
                _asset = Object.Instantiate(current);
                var list = new SerializedObject(_asset).FindProperty("m_RendererDataList");
                _renderer = Object.Instantiate(list.GetArrayElementAtIndex(0).objectReferenceValue);
                var post = AssetDatabase.LoadMainAssetAtPath(
                    "Packages/com.unity.render-pipelines.universal/Runtime/Data/PostProcessData.asset");
                Require(post != null, "URP's PostProcessData is missing: SMAA needs it");
                Set(_renderer, "postProcessData", p => p.objectReferenceValue = post);
                Set(_asset, "m_RendererDataList.Array.data[0]", p => p.objectReferenceValue = _renderer);
                Set(_asset, "m_MainLightShadowsSupported", p => p.boolValue = true);
                Set(_asset, "m_MainLightShadowmapResolution", p => p.intValue = 4096);
                Set(_asset, "m_ShadowCascadeCount", p => p.intValue = 4);
                Set(_asset, "m_ShadowDistance", p => p.floatValue = 80);
                Set(_asset, "m_SoftShadowsSupported", p => p.boolValue = true);
                Set(_asset, "m_SoftShadowQuality", p => p.intValue = 3); // High
                QualitySettings.renderPipeline = (RenderPipelineAsset)_asset;
                ShaderUtil.allowAsyncCompilation = false;

                Set(Urp(sun.gameObject, "UniversalAdditionalLightData"), "m_SoftShadowQuality", p => p.intValue = 3);
                foreach (var camera in cameras)
                {
                    var data = Urp(camera.gameObject, "UniversalAdditionalCameraData");
                    Set(data, "m_RenderPostProcessing", p => p.boolValue = true);
                    Set(data, "m_Antialiasing", p => p.intValue = 2);        // SMAA
                    Set(data, "m_AntialiasingQuality", p => p.intValue = 2); // High
                }
            }

            static Component Urp(GameObject on, string type)
            {
                var t = Type.GetType($"UnityEngine.Rendering.Universal.{type}, Unity.RenderPipelines.Universal.Runtime", true);
                return on.TryGetComponent(t, out var found) ? found : on.AddComponent(t);
            }

            static void Set(Object target, string path, Action<SerializedProperty> write)
            {
                var serialized = new SerializedObject(target);
                var property = serialized.FindProperty(path);
                Require(property != null, $"{target.GetType().Name} has no {path}");
                write(property);
                serialized.ApplyModifiedPropertiesWithoutUndo();
            }

            public void Dispose()
            {
                QualitySettings.renderPipeline = _previous;
                ShaderUtil.allowAsyncCompilation = _async;
                Object.DestroyImmediate(_asset);
                Object.DestroyImmediate(_renderer);
            }
        }

        static string Demo()
        {
            const int Width = 1920, Height = 1080, InsetW = 640, InsetH = 360, Fps = 30;
            string folder = Environment.GetEnvironmentVariable("AGES_VIDEO_DIR");
            Require(!string.IsNullOrEmpty(folder), "set AGES_VIDEO_DIR");
            Directory.CreateDirectory(folder);

            using var stage = new Stage(track: false);
            // The stage's own pad would hide the demo track.
            Object.DestroyImmediate(GameObject.Find("Pad"));
            DemoScene();
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.2f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(45, 35, 0);

            var car = stage.Add(VehicleRigs.Sedan(Vector3.up * 0.55f, Quaternion.identity, new Color(0.1f, 0.35f, 0.8f), (asset, name) =>
            {
                // The new default shift point, so the demo shows it.
                if (asset is TransmissionSetupAsset box) box.changeUpRpm = 4000;
                return asset;
            }));
            car.Body.interpolation = RigidbodyInterpolation.None;

            var camera = new GameObject("Chase camera").AddComponent<Camera>();
            camera.fieldOfView = 55;
            var side = new GameObject("Side camera").AddComponent<Camera>();
            side.fieldOfView = 36;
            foreach (var view in new[] { camera, side })
            {
                view.clearFlags = CameraClearFlags.SolidColor;
                view.backgroundColor = new Color(0.55f, 0.68f, 0.82f);
            }
            using var quality = new DemoQuality(sun, camera, side);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.45f, 0.47f, 0.52f);
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            var inset = new RenderTexture(InsetW, InsetH, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            var picture = new Texture2D(Width, Height, TextureFormat.RGB24, false);

            void Render(Camera from, RenderTexture to, int x, int y)
            {
                var request = new RenderPipeline.StandardRequest { destination = to };
                Require(RenderPipeline.SupportsRenderRequest(from, request), "the render pipeline does not take a render request");
                RenderPipeline.SubmitRenderRequest(from, request);
                var previous = RenderTexture.active;
                RenderTexture.active = to;
                picture.ReadPixels(new Rect(0, 0, to.width, to.height), x, y);
                RenderTexture.active = previous;
            }

            var path = DemoPath();
            var wheels = car.Wheels.OrderByDescending(w => Mathf.Round(w.RestPosition.z * 10)).ThenBy(w => w.RestPosition.x).ToArray();
            var hud = new StringBuilder("[Script Info]\nScriptType: v4.00+\nPlayResX: 1920\nPlayResY: 1080\n\n[V4+ Styles]\n" +
                "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n" +
                "Style: D,Liberation Sans,38,&H00FFFFFF,&H00FFFFFF,&H00101010,&H00000000,1,0,0,0,100,100,0,0,1,3,0,7,0,0,0,1\n\n[Events]\n" +
                "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n");
            var inv = CultureInfo.InvariantCulture;
            string Stamp(int f) { int cs = Mathf.RoundToInt(f * 100f / Fps); return $"{cs / 360000}:{cs / 6000 % 60:00}:{cs / 100 % 60:00}.{cs % 100:00}"; }

            int index = 0, frame = 0, stopped = 0, lastGear = 0;
            float worstError = 0, lowestUp = 1, topSpeed = 0, shownAt = -10;
            float[] low = { 99, 99, 99, 99 }, high = { -99, -99, -99, -99 };
            var gears = new List<int>();
            var stills = new List<string>();
            var taken = new HashSet<string>();
            string shift = "";
            float cameraYaw = 0, lastViewYaw = 0, maxYawRate = 0, secondTurn = 0, maxRoll = 0;
            var yawPerSecond = new List<string>();
            stage.Step(90);
            try
            {
                for (; frame < 40 * Fps && stopped < Fps; frame++)
                {
                    var position = car.transform.position;
                    var flat = new Vector3(position.x, 0, position.z);
                    for (int k = index; k < Mathf.Min(index + 40, path.Count); k++)
                        if ((path[k].p - flat).sqrMagnitude < (path[index].p - flat).sqrMagnitude) index = k;
                    var here = path[index];
                    float speed = car.ForwardSpeed;
                    var aim = path[Mathf.Min(index + Mathf.RoundToInt(Mathf.Max(5, speed * 0.55f) * 2), path.Count - 1)].p;
                    var local = Quaternion.Inverse(car.transform.rotation) * (aim - flat);
                    float angle = Mathf.Atan2(2 * 2.7f * local.x, Mathf.Max(1, local.x * local.x + local.z * local.z));
                    car.Steering = Mathf.Clamp(angle / (36 * Mathf.Deg2Rad) * 1.2f, -1, 1);
                    bool done = here.speed <= 0 && speed < 0.6f;
                    float error = here.speed - speed;
                    // No brake at a standstill: that would select reverse.
                    car.Throttle = here.speed > 0 ? Mathf.Clamp01(error * 0.5f) : 0;
                    car.Brake = !done && error < -0.7f ? Mathf.Clamp01((-error - 0.7f) * 0.3f + (here.speed <= 0 ? 0.3f : 0)) : 0;
                    car.Handbrake = done ? 1 : 0;
                    if (done) stopped++;

                    stage.Step(2); // 60 Hz physics, 30 fps video
                    foreach (var wheel in car.Wheels) wheel.ApplyPose(1);

                    int gear = car.CurrentGear;
                    if (gear > 0 && gear != lastGear)
                    {
                        if (lastGear > 0) { shift = $"{(gear > lastGear ? "UP" : "DOWN")} {lastGear} > {gear}"; shownAt = frame; }
                        lastGear = gear;
                        gears.Add(gear);
                    }
                    topSpeed = Mathf.Max(topSpeed, car.SpeedKmh);
                    lowestUp = Mathf.Min(lowestUp, car.transform.up.y);
                    worstError = Mathf.Max(worstError, Vector3.Distance(here.p, new Vector3(car.transform.position.x, 0, car.transform.position.z)));
                    if (here.phase.StartsWith("bumps"))
                        for (int w = 0; w < 4; w++)
                        {
                            low[w] = Mathf.Min(low[w], wheels[w].SuspensionOffset);
                            high[w] = Mathf.Max(high[w], wheels[w].SuspensionOffset);
                        }

                    var forward = Vector3.ProjectOnPlane(car.transform.forward, Vector3.up).normalized;
                    // The yaw is kept here, not read back from the camera: its view direction is
                    // turned inwards from that yaw, and feeding it back spins the camera.
                    float heading = Mathf.Atan2(forward.x, forward.z) * Mathf.Rad2Deg;
                    float previousYaw = cameraYaw;
                    cameraYaw = frame == 0 ? heading : Mathf.LerpAngle(cameraYaw, heading, 1 - Mathf.Exp(-ChaseYawDamping / Fps));
                    var yaw = Quaternion.Euler(0, cameraYaw, 0);
                    camera.transform.position = car.transform.position + yaw * new Vector3(-3.6f, 2.6f, -7.5f);
                    camera.transform.rotation = Quaternion.LookRotation(
                        car.transform.position + Vector3.up * 0.5f + yaw * Vector3.forward * 1.5f - camera.transform.position, Vector3.up);
                    if (frame > 0)
                    {
                        float rate = Mathf.Abs(Mathf.DeltaAngle(previousYaw, cameraYaw)) * Fps;
                        maxYawRate = Mathf.Max(maxYawRate, rate);
                        // The view itself, per whole second of video.
                        secondTurn += Mathf.Abs(Mathf.DeltaAngle(lastViewYaw, camera.transform.eulerAngles.y));
                        if (frame % Fps == 0)
                        {
                            yawPerSecond.Add(secondTurn.ToString("F0", inv));
                            secondTurn = 0;
                        }
                        maxRoll = Mathf.Max(maxRoll, Mathf.Abs(Mathf.DeltaAngle(0, camera.transform.eulerAngles.z)));
                    }
                    lastViewYaw = camera.transform.eulerAngles.y;
                    var right = Vector3.Cross(Vector3.up, forward);
                    side.transform.position = car.transform.position - right * 6.2f + Vector3.up * 0.25f;
                    side.transform.LookAt(car.transform.position + Vector3.up * 0.15f);
                    Render(camera, target, 0, 0);
                    Render(side, inset, Width - InsetW - 20, 20);
                    File.WriteAllBytes(Path.Combine(folder, $"frame_{frame:D5}.jpg"), picture.EncodeToJPG(93));

                    // HUD: text, the side view's border and one bar per wheel (compression).
                    string from = Stamp(frame), to = Stamp(frame + 1);
                    void Label(string text) => hud.Append("Dialogue: 0,").Append(from).Append(',').Append(to).Append(",D,,0,0,0,,").Append(text).Append('\n');
                    void Bar(int x, int y, int w, int h, string colour, string alpha = "00") =>
                        Label($"{{\\pos({x},{y})\\bord0\\1c&H{colour}&\\1a&H{alpha}&\\p1}}m 0 0 l {w} 0 {w} {h} 0 {h}");
                    var t = car.Telemetry;
                    string gearText = t.gear < 0 ? "R" : t.gear == 0 ? (t.target_gear > 0 ? $"{t.target_gear} (shifting)" : "N") : t.gear.ToString();
                    Bar(20, 20, 760, 190, "000000", "70");
                    Label($"{{\\pos(40,32)}}{car.SpeedKmh.ToString("0", inv)} km/h    gear {gearText}");
                    Label($"{{\\pos(40,90)}}{t.engine_rpm.ToString("0", inv)} rpm    {(frame - shownAt < 36 ? shift : "")}");
                    Label($"{{\\pos(40,150)\\fs30}}{here.phase}");
                    Bar(20, 760, 420, 300, "000000", "70");
                    Label("{\\pos(40,770)\\fs30}suspension compression (cm)");
                    for (int w = 0; w < 4; w++)
                    {
                        float cm = (wheels[w].SuspensionOffset + wheels[w].setup.maxDrop) * 100;
                        int x = 55 + w * 95, h = Mathf.Clamp(Mathf.RoundToInt(cm * 8), 2, 176);
                        Bar(x, 1010 - h, 55, h, "30C0FF");
                        Label($"{{\\an8\\pos({x + 27},1015)\\fs28}}{new[] { "FL", "FR", "RL", "RR" }[w]} {cm.ToString("0", inv)}");
                    }
                    int ix = Width - InsetW - 20, iy = Height - InsetH - 20;
                    Bar(ix - 4, iy - 4, InsetW + 8, 4, "FFFFFF");
                    Bar(ix - 4, iy + InsetH, InsetW + 8, 4, "FFFFFF");
                    Bar(ix - 4, iy, 4, InsetH, "FFFFFF");
                    Bar(ix + InsetW, iy, 4, InsetH, "FFFFFF");
                    Label($"{{\\pos({ix + 12},{iy + 8})\\fs28}}side view");

                    // Stills: a shift, the acceleration, two on the bumps, the turn, the slalom.
                    void Still(string key, bool when) { if (when && taken.Add(key)) stills.Add($"{key} {(frame / (float)Fps).ToString("F2", inv)}"); }
                    Still("1-shift", frame - shownAt == 6);
                    Still("2-accelerating", here.p.z > 110 && here.phase.StartsWith("acc"));
                    Still("3-bumps", here.phase.StartsWith("bumps") && car.transform.position.z > BumpFrom + 8);
                    Still("4-bumps", here.phase.StartsWith("bumps") && car.transform.position.z > BumpTo - 5);
                    Still("5-turn", here.phase.StartsWith("180") && car.transform.position.x > 15);
                    Still("6-slalom", here.phase == "slalom" && car.transform.position.z < TurnFrom - 40);
                }
            }
            finally
            {
                target.Release();
                inset.Release();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(inset);
                Object.DestroyImmediate(picture);
            }
            File.WriteAllText(Path.Combine(folder, "hud.ass"), hud.ToString());
            File.WriteAllLines(Path.Combine(folder, "stills.txt"), stills);

            string travel = string.Join(" ", Enumerable.Range(0, 4).Select(w => ((high[w] - low[w]) * 100).ToString("F1", inv)));
            string summary = $"{frame} frames, top {topSpeed:F0} km/h, gears {string.Join(" ", gears)}, bump travel {travel} cm, " +
                             $"path error {worstError:F1} m, lowest up.y {lowestUp:F2}, stopped {stopped >= Fps}";
            Debug.Log("AGES-INFO vehicle.demo: " + summary);
            Debug.Log($"AGES-INFO vehicle.demo.camera: max yaw rate {maxYawRate.ToString("F1", inv)} deg/s, max roll " +
                      $"{maxRoll.ToString("F2", inv)} deg, degrees turned in each second: {string.Join(" ", yawPerSecond)}");
            Require(maxYawRate < 90 && maxRoll < 0.5f, $"the chase camera spins ({maxYawRate:F0} deg/s) or rolls ({maxRoll:F1} deg)");
            Require(gears.Contains(2) && gears.Contains(3), "no automatic shifts to third: " + summary);
            Require(Enumerable.Range(0, 4).All(w => high[w] - low[w] > 0.03f), "the suspension did not move 3 cm on the bumps: " + summary);
            Require(worstError < 4 && lowestUp > 0.85f && stopped >= Fps, "the drive left the course or did not stop: " + summary);
            return summary;
        }

    }
}
