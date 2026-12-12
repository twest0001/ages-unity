// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The batch acceptance run and approval video (no -quit):
//   -executeMethod Ages.Samples.FaceRigDemos.FaceRigDemo.Run -frameDir <dir> -stillDir <dir> -guiDir <dir>
// Checks first (validator, binding layout), then Play mode: the batched runtime
// path draws every frame, and the editor windows are captured at the end.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.Facerig;
using Ages.Facerig.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Samples.FaceRigDemos
{
    public static unsafe class FaceRigDemo
    {
        const string Pending = "FaceRigDemo.Pending", Failures = "FaceRigDemo.Failed";
        const int Width = 1920, Height = 1080, Fps = 30;
        // Segment ends, in seconds.
        const float Controls = 12f, Correct = 19f, Drivers = 27f, End = 33f, Total = 37f;
        static readonly (float time, string name)[] Stills =
        {
            (1.5f, "1-jaw-open"), (6.2f, "2-brows-down-blink"), (9.4f, "3-smile-blush"),
            (15.1f, "4-corrective-on-off"), (20.4f, "5-pose-driver-gaze"), (31.0f, "6-48-faces"),
            (33.3f, "7-eyes-open"), (33.8f, "8-eyes-half-closed"), (34.3f, "9-eyes-closed"),
        };

        public static void Run()
        {
            int failed = 0;
            try
            {
                failed += Ages.Facerig.EditorTests.Validation.Checks();
                var layout = Ages.EditorTools.BindingLayoutCheck.Check();
                bool bound = layout.Problems.Count == 0 && layout.Structs > 0;
                if (!bound) failed++;
                Debug.Log($"AGES-{(bound ? "PASS" : "FAIL")} facerig.bindings-layout | {layout.Headers} headers, " +
                          $"{layout.Structs} structs {string.Join(" / ", layout.Problems)}");
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                failed++;
            }
            EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects);
            SessionState.SetInt(Failures, failed);
            SessionState.SetBool(Pending, true);
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(Pending, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static string Arg(string name)
        {
            var args = Environment.GetCommandLineArgs();
            int at = Array.IndexOf(args, name);
            if (at < 0) throw new ArgumentException(name + " <dir> is required");
            Directory.CreateDirectory(args[at + 1]);
            return args[at + 1];
        }

        static void Check(string name, bool ok, string detail = "")
        {
            if (!ok) SessionState.SetInt(Failures, SessionState.GetInt(Failures, 0) + 1);
            Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} facerig.{name} | {detail}");
        }

        static int s_Frame = -1, s_Waited, s_PosedAt, s_Shot, s_ShotFrame;
        static AgesFaceRig s_Hero, s_Twin;
        static readonly List<AgesFaceRig> s_Crowd = new List<AgesFaceRig>();
        static Camera s_Camera;
        static UniversalRenderPipelineAsset s_Pipeline;
        static Hud s_Hud;
        static RenderTexture s_Texture;
        static Texture2D s_Image;
        static double s_Milliseconds;
        static int s_Timed;

        static void Update()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            try
            {
                if (s_Shots != null) { Shots(); return; }
                if (s_Frame < 0)
                {
                    Setup();
                    s_Frame = 0;
                    Pose(0f);
                    return;
                }
                // The face system evaluates in LateUpdate: wait for a player frame after posing.
                if (Time.frameCount < s_PosedAt + 2 || ++s_Waited < 1) return;
                float time = s_Frame / (float)Fps;
                if (s_Frame == 20) RuntimeCheck();
                if (time >= Drivers && time < End) { s_Milliseconds += FaceRigSystem.LastMilliseconds; s_Timed++; }
                s_Hud.Show(time, s_Hero, s_Twin);
                string path = Path.Combine(Arg("-frameDir"), $"frame_{s_Frame:D5}.png");
                Capture(path);
                foreach (var (t, name) in Stills)
                    if (s_Frame == Mathf.RoundToInt(t * Fps)) File.Copy(path, Path.Combine(Arg("-stillDir"), name + ".png"), true);
                s_Frame++;
                s_Waited = 0;
                if (s_Frame < Total * Fps) { Pose(s_Frame / (float)Fps); return; }
                Check("demo", true, $"{s_Frame} frames, 48 faces: {s_Milliseconds / Math.Max(1, s_Timed):0.000} ms a batched update (editor)");
                PlanShots();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Check("demo", false, e.Message);
                Finish();
            }
        }

        // ---- scene ------------------------------------------------------------

        static void Quality()
        {
            var asset = s_Pipeline = Object.Instantiate((UniversalRenderPipelineAsset)GraphicsSettings.currentRenderPipeline);
            var so = new SerializedObject(asset);
            void Set(string field, int value)
            {
                var p = so.FindProperty(field);
                if (p == null) { Debug.Log("AGES-INFO facerig.quality: no field " + field); return; }
                if (p.propertyType == SerializedPropertyType.Boolean) p.boolValue = value != 0;
                else p.intValue = value;
            }
            Set("m_MainLightShadowsSupported", 1);
            Set("m_MainLightShadowmapResolution", 4096);
            Set("m_ShadowCascadeCount", 4);
            Set("m_SoftShadowsSupported", 1);
            Set("m_SoftShadowQuality", 3);
            so.FindProperty("m_Cascade4Split").vector3Value = new Vector3(0.22f, 0.38f, 0.6f);
            so.ApplyModifiedPropertiesWithoutUndo();
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
        }

        static void Setup()
        {
            ShaderUtil.allowAsyncCompilation = false;
            Quality();
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.30f, 0.31f, 0.36f);
            RenderSettings.skybox = null;
            var sun = Object.FindAnyObjectByType<Light>();
            sun.transform.rotation = Quaternion.Euler(32f, 152f, 0f);
            sun.color = new Color(1f, 0.95f, 0.88f);
            sun.intensity = 1.5f;
            sun.shadows = LightShadows.Soft;
            sun.shadowBias = 0.05f;
            var fill = new GameObject("Fill").AddComponent<Light>();
            fill.type = LightType.Directional;
            fill.transform.rotation = Quaternion.Euler(8f, 232f, 0f);
            fill.color = new Color(0.55f, 0.68f, 1f);
            fill.intensity = 0.45f;

            s_Camera = Camera.main;
            s_Camera.fieldOfView = 30f;
            s_Camera.nearClipPlane = 0.2f;
            s_Camera.clearFlags = CameraClearFlags.SolidColor;
            s_Camera.backgroundColor = new Color(0.055f, 0.065f, 0.085f);
            var data = s_Camera.GetUniversalAdditionalCameraData();
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            data.renderShadows = true;

            var rig = ScriptableObject.CreateInstance<FaceRigAsset>();
            rig.SetBlob(FaceRigRig.Description().Cook());
            var parts = FaceRigRig.Meshes();
            s_Hero = FaceRigRig.Build("Hero", rig, parts, Vector3.zero, 10f);
            s_Twin = FaceRigRig.Build("Twin", rig, parts, Vector3.zero, 10f);
            s_Twin.lod = 1;
            for (int i = 0; i < 48; i++)
            {
                var at = new Vector3((i % 8 - 3.5f) * 2.3f, (2.5f - i / 8) * 2.85f, 0f);
                s_Crowd.Add(FaceRigRig.Build("Crowd " + i, rig, parts, at, 10f));
            }
            s_Hud = new Hud(s_Camera);
            s_Texture = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            s_Image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            // The first renders of a fresh scene come out dark.
            for (int i = 0; i < 4; i++) Capture(null);
        }

        // ---- timeline ---------------------------------------------------------

        // 0 outside [a, d], eased up over [a, b] and down over [c, d].
        static float Env(float t, float a, float b, float c, float d) =>
            Mathf.SmoothStep(0f, 1f, Mathf.InverseLerp(a, b, t)) * (1f - Mathf.SmoothStep(0f, 1f, Mathf.InverseLerp(c, d, t)));

        static void Set(AgesFaceRig face, int control, float value) => face.SetControl(AgesFaceRig.ControlKind.Gui, control, value);

        static void Pose(float t)
        {
            var v = new float[FaceRigRig.Gui.Length];
            bool one = t < Controls, two = t >= Controls && t < Correct, three = t >= Correct && t < Drivers, four = t >= Drivers && t < End, five = t >= End;
            if (one)
            {
                v[FaceRigRig.Jaw] = Env(t, 0.5f, 1.3f, 1.9f, 2.5f) + 0.65f * Env(t, 2.6f, 2.95f, 2.95f, 3.3f);
                v[FaceRigRig.Brow] = Env(t, 3.3f, 4f, 4.5f, 5f) - Env(t, 5.2f, 5.9f, 6.6f, 7.2f);
                v[FaceRigRig.Blink] = Env(t, 6.0f, 6.15f, 6.3f, 6.45f) + Env(t, 7.2f, 7.35f, 7.45f, 7.6f);
                v[FaceRigRig.Smile] = Env(t, 7.7f, 8.8f, 9.6f, 10f) - Env(t, 10f, 10.5f, 10.7f, 11.2f);
                v[FaceRigRig.Pucker] = Env(t, 11f, 11.4f, 11.6f, 12f);
            }
            else if (two)
            {
                float u = t - Controls;
                v[FaceRigRig.Smile] = Env(u, 0.4f, 1.4f, 6.1f, 6.8f);
                v[FaceRigRig.Jaw] = Env(u, 1.8f, 2.8f, 3.6f, 4.3f) + Env(u, 4.4f, 5.2f, 5.7f, 6.6f);
            }
            else if (three)
            {
                float u = t - Correct;
                // right, left, up, down, then a full circle
                v[FaceRigRig.LookX] = Env(u, 0.3f, 1f, 1.7f, 2.3f) - Env(u, 2.3f, 2.9f, 3.4f, 3.9f);
                v[FaceRigRig.LookY] = Env(u, 3.9f, 4.5f, 4.8f, 5.3f) - Env(u, 5.3f, 5.8f, 6.2f, 6.6f);
                if (u > 6.4f)
                {
                    float k = Env(u, 6.4f, 6.8f, 7.6f, 8f), angle = (u - 6.4f) / 1.5f * 2f * Mathf.PI;
                    v[FaceRigRig.LookX] += k * Mathf.Cos(angle);
                    v[FaceRigRig.LookY] += k * Mathf.Sin(angle);
                }
            }

            else if (five)
            {
                float u = t - End;
                // Slow blink, a held half blink, a quick one.
                v[FaceRigRig.Blink] = Env(u, 0.45f, 1.15f, 1.5f, 2.1f) + 0.5f * Env(u, 2.2f, 2.5f, 2.9f, 3.2f)
                    + Env(u, 3.35f, 3.5f, 3.6f, 3.75f);
            }

            s_Hero.gameObject.SetActive(!four);
            s_Twin.gameObject.SetActive(two);
            foreach (var face in s_Crowd) face.gameObject.SetActive(four);

            // The panel takes the right of the frame, so the head sits left of centre.
            var look = new Vector3(0f, 0.15f, 0f);
            float distance = 6.5f, shift = 0.8f;
            if (two)
            {
                s_Hero.transform.position = new Vector3(1.15f, 0f, 0f);
                s_Twin.transform.position = new Vector3(-1.15f, 0f, 0f);
                distance = 7.4f;
                shift = 0f;
                look.y = 0.12f;
            }
            else s_Hero.transform.position = Vector3.zero;
            if (four)
            {
                float k = Mathf.SmoothStep(0f, 1f, (t - Drivers) / 3f);
                distance = Mathf.Lerp(24f, 34f, k);
                shift = -3.2f * distance / 34f; // right of the title
                look = Vector3.zero;
            }
            if (five)
            {
                distance = 2.7f;
                shift = 0f;
                look = new Vector3(0f, 0.22f, 0f);
            }
            s_Pipeline.shadowDistance = distance + (five ? 1.5f : 8f);
            // Facing back along -z: the camera's right is world -x.
            var eye = look + new Vector3(-shift, 0f, distance);
            s_Camera.transform.SetPositionAndRotation(eye, Quaternion.LookRotation(Vector3.back));

            if (one || three || five)
                for (int c = 0; c < v.Length; c++) Set(s_Hero, c, v[c]);
            if (two)
                for (int c = 0; c < v.Length; c++) { Set(s_Hero, c, v[c]); Set(s_Twin, c, v[c]); }
            if (four)
                for (int i = 0; i < s_Crowd.Count; i++)
                {
                    float p = i * 1.7f;
                    var face = s_Crowd[i];
                    Set(face, FaceRigRig.Jaw, Mathf.Max(0f, Mathf.Sin(t * 5f + p)) * (i % 3 == 0 ? 1f : 0.5f));
                    Set(face, FaceRigRig.Brow, Mathf.Sin(t * 2.1f + p * 0.7f));
                    Set(face, FaceRigRig.Smile, Mathf.Sin(t * 1.6f + p * 1.3f));
                    Set(face, FaceRigRig.Pucker, Mathf.Max(0f, Mathf.Sin(t * 1.3f + p * 2.1f) - 0.5f) * 2f);
                    Set(face, FaceRigRig.Blink, Mathf.Max(0f, Mathf.Sin(t * 2.6f + p) - 0.85f) / 0.15f);
                    Set(face, FaceRigRig.LookX, Mathf.Sin(t * 1.9f + p * 0.9f));
                    Set(face, FaceRigRig.LookY, Mathf.Cos(t * 1.4f + p * 1.1f) * 0.8f);
                }
            s_PosedAt = Time.frameCount;
        }

        // The ticker's batched jobs must have moved the jaw and written the weights.
        static void RuntimeCheck()
        {
            float jaw = s_Hero.controls[FaceRigRig.Jaw];
            var bone = s_Hero.joints[1].target;
            float expected = Mathf.Sin(0.34f * jaw / 2f);
            Check("runtime_batched_jaw", FaceRigSystem.FaceCount >= 1 && Mathf.Abs(bone.localRotation.x - expected) < 1e-4f,
                $"jaw {jaw:0.00}, bone x {bone.localRotation.x:0.0000}, expected {expected:0.0000}, {FaceRigSystem.FaceCount} faces");
        }

        // ---- on-screen panel --------------------------------------------------

        sealed class Hud
        {
            readonly Transform _root;
            readonly List<GameObject> _pool = new List<GameObject>();
            readonly List<GameObject> _texts = new List<GameObject>();
            readonly Dictionary<Color, Material> _paint = new Dictionary<Color, Material>();
            readonly Font _font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            int _quad, _text;

            static readonly Color White = new Color(0.92f, 0.94f, 0.97f), Grey = new Color(0.5f, 0.55f, 0.63f),
                Track = new Color(0.14f, 0.16f, 0.2f), Blue = new Color(0.25f, 0.62f, 1f), Orange = new Color(1f, 0.62f, 0.18f),
                Green = new Color(0.35f, 0.85f, 0.5f);

            public Hud(Camera camera)
            {
                _root = new GameObject("Panel").transform;
                _root.SetParent(camera.transform, false);
                _root.localPosition = new Vector3(0, 0, 3);
            }

            // x, y in screen units: x -1..1 (right edge = 1), y -0.5625..0.5625.
            static Vector3 At(float x, float y, float z = 0f)
            {
                float half = 3f * Mathf.Tan(15f * Mathf.Deg2Rad) * Width / Height;
                return new Vector3(x * half, y * half, z);
            }

            void Quad(float left, float y, float width, float height, Color colour, float z = 0f)
            {
                if (_quad == _pool.Count)
                {
                    var go = GameObject.CreatePrimitive(PrimitiveType.Quad);
                    Object.Destroy(go.GetComponent<Collider>());
                    go.transform.SetParent(_root, false);
                    go.GetComponent<MeshRenderer>().shadowCastingMode = ShadowCastingMode.Off;
                    _pool.Add(go);
                }
                if (!_paint.TryGetValue(colour, out var material))
                {
                    material = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
                    material.SetColor("_BaseColor", colour);
                    _paint.Add(colour, material);
                }
                var quad = _pool[_quad++];
                quad.SetActive(true);
                quad.GetComponent<MeshRenderer>().sharedMaterial = material;
                quad.transform.localPosition = At(left + width / 2f, y, z);
                var size = At(width, height);
                quad.transform.localScale = new Vector3(size.x, size.y, 1f);
            }

            void Text(float x, float y, string text, Color colour, float size = 1f, TextAnchor anchor = TextAnchor.MiddleLeft)
            {
                if (_text == _texts.Count)
                {
                    var go = new GameObject("Text", typeof(TextMesh));
                    go.transform.SetParent(_root, false);
                    var mesh = go.GetComponent<TextMesh>();
                    mesh.font = _font;
                    mesh.fontSize = 72;
                    go.GetComponent<MeshRenderer>().sharedMaterial = _font.material;
                    _texts.Add(go);
                }
                var item = _texts[_text++];
                item.SetActive(true);
                item.transform.localPosition = At(x, y, -0.001f);
                var t = item.GetComponent<TextMesh>();
                t.text = text;
                t.color = colour;
                t.anchor = anchor;
                t.characterSize = 0.0052f * size;
            }

            // A labelled bar; signed values grow from the middle.
            void Bar(ref float y, string name, float value, Color colour, bool signed = false)
            {
                const float Left = 0.56f, Length = 0.30f;
                Text(0.30f, y, name, White, 0.85f);
                Quad(Left, y, Length, 0.018f, Track, 0.001f);
                float v = Mathf.Clamp(value, signed ? -1f : 0f, 1f);
                float from = signed ? Left + Length / 2f : Left, to = from + v * (signed ? Length / 2f : Length);
                if (Mathf.Abs(to - from) > 0.001f) Quad(Mathf.Min(from, to), y, Mathf.Abs(to - from), 0.018f, colour);
                Text(0.875f, y, value.ToString("0.00"), Grey, 0.8f);
                y -= 0.036f;
            }

            static float[] Values(AgesFaceRig face, int stage)
            {
                var handle = AgesFacerigLibrary.Handle;
                float* values = stackalloc float[64];
                uint count;
                AgesCore.Check(handle.Api.instance_get_values(handle.Context, face.Instance, stage, values, 64, &count), "instance_get_values");
                var result = new float[count];
                for (int i = 0; i < count; i++) result[i] = values[i];
                return result;
            }

            void Header(ref float y, string text)
            {
                y -= 0.012f;
                Text(0.30f, y, text, Grey, 0.8f);
                y -= 0.04f;
            }

            void Title(string title, string subtitle)
            {
                Text(-0.96f, 0.505f, "AGES Face Rig", Grey, 0.9f);
                Text(-0.96f, 0.45f, title, White, 1.5f);
                Text(-0.96f, 0.40f, subtitle, Grey, 0.9f);
            }

            public void Show(float time, AgesFaceRig hero, AgesFaceRig twin)
            {
                _quad = _text = 0;
                // The close-up's face is nearer than the panel's usual 3 units.
                float near = time < End ? 1f : 0.3f;
                _root.localPosition = new Vector3(0, 0, 3f * near);
                _root.localScale = Vector3.one * near;
                float y = 0.40f;
                if (time < Controls)
                {
                    Title("Controls drive bones, shapes and materials", "7 GUI sliders -> 11 raw controls -> 8 joints, 6 blend shapes, 1 material map");
                    Header(ref y, "GUI CONTROLS (input)");
                    for (int c = 0; c < FaceRigRig.Gui.Length; c++) Bar(ref y, FaceRigRig.Gui[c], hero.controls[c], Blue, c == 1 || c == 2 || c >= 5);
                    var raw = Values(hero, AgesFacerigH.AGES_FACERIG_STAGE_RAW);
                    Header(ref y, "RAW CONTROLS (evaluated)");
                    for (int c = 0; c < 7; c++) Bar(ref y, FaceRigRig.Raw[c], raw[c], Orange);
                    Header(ref y, "MATERIAL MAP");
                    Bar(ref y, "cheek blush", raw[3], Green);
                }
                else if (time < Correct)
                {
                    Title("Corrective shape: jaw open x smile", "Same controls on both heads. LOD 1 drops the corrective.");
                    Text(-0.45f, -0.46f, "LOD 0: corrective ON", Green, 1.2f, TextAnchor.MiddleCenter);
                    Text(0.45f, -0.46f, "LOD 1: corrective OFF", Orange, 1.2f, TextAnchor.MiddleCenter);
                    float jaw = hero.controls[FaceRigRig.Jaw], smile = Mathf.Max(0f, hero.controls[FaceRigRig.Smile]);
                    var value = Values(hero, AgesFacerigH.AGES_FACERIG_STAGE_CORRECTIVE);
                    Text(0f, -0.52f, $"jaw_open {jaw:0.00}  x  smile {smile:0.00}  =  corrective {value[0]:0.00}", White, 1f, TextAnchor.MiddleCenter);
                }
                else if (time < Drivers)
                {
                    Title("Pose drivers (radial basis)", "Gaze weighs 5 stored poses: brows, lids and mouth corners follow");
                    var raw = Values(hero, AgesFacerigH.AGES_FACERIG_STAGE_RAW);
                    var pose = Values(hero, AgesFacerigH.AGES_FACERIG_STAGE_POSE);
                    Header(ref y, "GAZE (input)");
                    const float Size = 0.22f, Left = 0.48f;
                    float cy = y - Size / 2f;
                    Quad(Left, cy, Size, Size, Track, 0.002f);
                    Quad(Left, cy, Size, 0.002f, Grey, 0.001f);
                    Quad(Left + Size / 2f - 0.001f, cy, 0.002f, Size, Grey, 0.001f);
                    float gx = hero.controls[FaceRigRig.LookX], gy = hero.controls[FaceRigRig.LookY];
                    Quad(Left + Size / 2f + gx * Size * 0.45f - 0.014f, cy + gy * Size * 0.45f, 0.028f, 0.028f, Blue);
                    y -= Size + 0.03f;
                    Header(ref y, "POSE WEIGHTS (solver output)");
                    for (int p = 0; p < pose.Length; p++) Bar(ref y, FaceRigRig.PoseNames[p], pose[p], Orange);
                    Header(ref y, "RAW CONTROLS");
                    for (int c = 7; c < 11; c++) Bar(ref y, FaceRigRig.Raw[c], raw[c], Blue);
                }
                else if (time >= End)
                {
                    Title("Blink, close up", "ctl_blink turns the two lid bones");
                    Bar(ref y, FaceRigRig.Gui[FaceRigRig.Blink], hero.controls[FaceRigRig.Blink], Blue);
                }
                else
                {
                    Title("48 faces, one batched update", $"{FaceRigSystem.FaceCount} faces evaluated in parallel jobs, one shared rig asset");
                }
                for (int i = _quad; i < _pool.Count; i++) _pool[i].SetActive(false);
                for (int i = _text; i < _texts.Count; i++) _texts[i].SetActive(false);
            }
        }

        static void Capture(string path)
        {
            var request = new RenderPipeline.StandardRequest { destination = s_Texture };
            if (RenderPipeline.SupportsRenderRequest(s_Camera, request)) RenderPipeline.SubmitRenderRequest(s_Camera, request);
            else
            {
                s_Camera.targetTexture = s_Texture;
                s_Camera.Render();
                s_Camera.targetTexture = null;
            }
            if (path == null) return;
            var active = RenderTexture.active;
            RenderTexture.active = s_Texture;
            s_Image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = active;
            File.WriteAllBytes(path, s_Image.EncodeToPNG());
        }

        // ---- editor windows, offscreen ----------------------------------------

        const BindingFlags Any = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
        static List<(string name, int width, int height, Action<VisualElement> fill)> s_Shots;
        static GameObject s_Doc;
        static PanelSettings s_Panel;
        static RenderTexture s_Shown;

        static void PlanShots()
        {
            var face = s_Hero;
            face.gameObject.SetActive(true);
            foreach (var c in s_Crowd) c.gameObject.SetActive(false);
            Set(face, FaceRigRig.Jaw, 0.6f);
            Set(face, FaceRigRig.Smile, 0.8f);
            Selection.activeGameObject = face.gameObject;
            void Window(Type type, VisualElement host)
            {
                var theme = typeof(Ages.EditorKit.AgesWindow).GetField("s_ThemeOverride", Any);
                theme.SetValue(null, (bool?)true);
                try
                {
                    var window = (Ages.EditorKit.AgesWindow)ScriptableObject.CreateInstance(type);
                    type.GetField("face", Any)?.SetValue(window, face);
                    window.BuildInto(host);
                }
                finally { theme.SetValue(null, null); }
            }
            void Inspector(Object target, VisualElement host)
            {
                var scroll = new ScrollView();
                scroll.style.flexGrow = 1;
                scroll.style.paddingLeft = 14;
                var title = new Label(target.GetType().Name + "  -  " + target.name);
                title.style.unityFontStyleAndWeight = FontStyle.Bold;
                scroll.Add(title);
                var inspector = new InspectorElement(target);
                inspector.Bind(new SerializedObject(target));
                scroll.Add(inspector);
                host.Add(scroll);
            }
            s_Shots = new List<(string, int, int, Action<VisualElement>)>
            {
                ("FaceControlBoard", 820, 760, host => Window(typeof(FaceControlBoard), host)),
                ("FaceRigDebugger", 900, 700, host => Window(typeof(FaceRigDebugger), host)),
                ("inspector-AgesFaceRig", 460, 1100, host => Inspector(face, host)),
                ("inspector-FaceRigAsset", 460, 700, host => Inspector(face.rig, host)),
            };
            s_Shot = -1;
        }

        static void Shots()
        {
            if (s_Shot >= 0)
            {
                if (++s_ShotFrame < 30) return;
                var previous = RenderTexture.active;
                RenderTexture.active = s_Shown;
                var texture = new Texture2D(s_Shown.width, s_Shown.height, TextureFormat.RGB24, false);
                texture.ReadPixels(new Rect(0, 0, s_Shown.width, s_Shown.height), 0, 0);
                RenderTexture.active = previous;
                File.WriteAllBytes(Path.Combine(Arg("-guiDir"), s_Shots[s_Shot].name + ".png"), texture.EncodeToPNG());
                Object.DestroyImmediate(texture);
                Object.DestroyImmediate(s_Doc);
                Object.DestroyImmediate(s_Panel);
                s_Shown.Release();
            }
            if (++s_Shot >= s_Shots.Count)
            {
                Check("window_shots", true, $"{s_Shots.Count} windows");
                Finish();
                return;
            }
            var job = s_Shots[s_Shot];
            s_ShotFrame = 0;
            s_Shown = new RenderTexture(job.width, job.height, 24, RenderTextureFormat.ARGB32);
            s_Shown.Create();
            s_Panel = ScriptableObject.CreateInstance<PanelSettings>();
            s_Panel.targetTexture = s_Shown;
            s_Panel.themeStyleSheet = AssetDatabase.LoadAssetAtPath<ThemeStyleSheet>("Packages/com.twest.ages.editor/Editor/Capture/AgesCapture.tss");
            s_Panel.scaleMode = PanelScaleMode.ConstantPixelSize;
            s_Panel.clearColor = true;
            s_Panel.colorClearValue = new Color32(56, 56, 56, 255);
            s_Doc = new GameObject("capture");
            var doc = s_Doc.AddComponent<UIDocument>();
            doc.panelSettings = s_Panel;
            var host = new VisualElement();
            host.style.width = job.width;
            host.style.height = job.height;
            var capture = typeof(Ages.EditorKit.AgesWindow).Assembly.GetType("Ages.EditorKit.AgesWindowCapture");
            if (capture?.GetMethod("EditorCommonSheet", Any)?.Invoke(null, new object[] { true }) is StyleSheet sheet) host.styleSheets.Add(sheet);
            host.AddToClassList("unity-theme-dark");
            doc.rootVisualElement.Add(host);
            job.fill(host);
        }

        static void Finish()
        {
            int failed = SessionState.GetInt(Failures, 0);
            SessionState.EraseBool(Pending);
            EditorApplication.update -= Update;
            Debug.Log($"AGES-INFO facerig acceptance done, {failed} failed");
            EditorApplication.Exit(failed == 0 ? 0 : 1);
        }
    }
}
