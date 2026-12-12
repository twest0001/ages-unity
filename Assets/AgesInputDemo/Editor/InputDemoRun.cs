// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): validator, a scripted two-player demo rendered offline
// (stills and video frames under Library/InputDemo/), then the editor window captures.
//   -executeMethod Ages.InputMapping.Demo.InputDemoRun.Run
//
// Two virtual keyboards and a virtual gamepad are fed through the real Input System; the
// library reads those devices, evaluates triggers, modifiers and remaps, and the demo moves
// two characters only from what the library reports.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Text;
using Ages.EditorKit;
using Ages.InputMapping.Tests;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.LowLevel;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UI;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.InputMapping.Demo
{
    public static class InputDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 24;
        const float HoldSeconds = 0.6f;
        const string Folder = "Assets/AgesInputDemo/";
        static int _failures;

        static void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS {name} | {detail}");
            else
            {
                _failures++;
                Debug.LogError($"AGES-FAIL {name} | {detail}");
            }
        }

        public static void Run()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                Check("input.validator", InputValidator.RunChecks(), "layout, assets, press, audit, windows");
                Record();
            }
            catch (Exception e)
            {
                Check("input.demo", false, e.ToString());
            }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE input | {_failures} failures");
            if (_failures > 0) EditorApplication.Exit(1);
            else AgesWindowCapture.CaptureDocs(); // enters Play mode, captures every window, exits
        }

        // ---- pipeline ----------------------------------------------------------

        static void SetProp(SerializedObject so, string name, Action<SerializedProperty> set)
        {
            var p = so.FindProperty(name);
            if (p == null) { Check("input.urp_property_" + name, false, "missing"); return; }
            set(p);
        }

        static UniversalRenderPipelineAsset Pipeline()
        {
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.renderingMode = RenderingMode.ForwardPlus;
            data.rendererFeatures.Clear();
            EditorUtility.SetDirty(data);
            var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var so = new SerializedObject(asset);
            var list = so.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            SetProp(so, "m_DefaultRendererIndex", p => p.intValue = 0);
            SetProp(so, "m_MainLightShadowsSupported", p => p.boolValue = true);
            SetProp(so, "m_MainLightShadowmapResolution", p => p.intValue = 4096);
            SetProp(so, "m_ShadowCascadeCount", p => p.intValue = 4);
            SetProp(so, "m_ShadowDistance", p => p.floatValue = 36f);
            SetProp(so, "m_Cascade4Split", p => p.vector3Value = new Vector3(0.12f, 0.3f, 0.6f));
            SetProp(so, "m_SoftShadowsSupported", p => p.boolValue = true);
            SetProp(so, "m_SoftShadowQuality", p => p.intValue = 3); // High
            SetProp(so, "m_SupportsHDR", p => p.boolValue = true);
            so.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            return asset;
        }

        // ---- scene -------------------------------------------------------------

        static Material Lit(string name, Color color, float smoothness)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        static GameObject Solid(PrimitiveType type, string name, Vector3 pos, Vector3 scale, Material m)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.SetPositionAndRotation(pos, Quaternion.identity);
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = m;
            return go;
        }

        static Text Label(Transform parent, string name, Vector2 anchoredPos, Vector2 size, int fontSize, TextAnchor anchor, Color color)
        {
            var go = new GameObject(name, typeof(RectTransform));
            go.transform.SetParent(parent, false);
            var rt = (RectTransform)go.transform;
            rt.anchorMin = rt.anchorMax = rt.pivot = new Vector2(0f, 1f);
            rt.anchoredPosition = anchoredPos;
            rt.sizeDelta = size;
            var t = go.AddComponent<Text>();
            t.font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            t.fontSize = fontSize;
            t.alignment = anchor;
            t.color = color;
            t.horizontalOverflow = HorizontalWrapMode.Overflow;
            t.verticalOverflow = VerticalWrapMode.Overflow;
            t.raycastTarget = false;
            return t;
        }

        static Image Panel(Transform parent, string name, Vector2 pos, Vector2 size, Color color)
        {
            var go = new GameObject(name, typeof(RectTransform));
            go.transform.SetParent(parent, false);
            var rt = (RectTransform)go.transform;
            rt.anchorMin = rt.anchorMax = rt.pivot = new Vector2(0f, 1f);
            rt.anchoredPosition = pos;
            rt.sizeDelta = size;
            var img = go.AddComponent<Image>();
            img.color = color;
            img.raycastTarget = false;
            return img;
        }

        // ---- input assets ------------------------------------------------------

        static AgesInputAction Action(string name, InputValueType type)
        {
            var a = ScriptableObject.CreateInstance<AgesInputAction>();
            a.name = name;
            a.valueType = type;
            return a;
        }

        static InputKeyMapping Map(AgesInputAction action, string key, string name, params InputModifierSettings[] modifiers) =>
            new InputKeyMapping { action = action, key = key, mappableName = name, modifiers = new List<InputModifierSettings>(modifiers) };

        // ---- actors ------------------------------------------------------------

        sealed class Actor
        {
            public string Name;
            public GameObject Body, Disc;
            public Material DiscMaterial;
            public AgesPlayerInput Player;
            public InputDevice Keyboard;
            public Vector3 Position, Start;
            public float VY;
            public int Jumps, Interactions, Cancels;
            public float HoldStart = -1f, FlashUntil, FlashRed;
            public string Held = "";
            public string Binding = "";
            public AgesInputAction Move, Jump, Interact;
        }

        static Actor MakeActor(string name, Color color, Vector3 start, Keyboard kb, AgesInputContext context, Gamepad pad)
        {
            var a = new Actor { Name = name, Start = start, Position = start, Keyboard = kb };
            a.Body = Solid(PrimitiveType.Capsule, name, start, Vector3.one, Lit(name + "Body", color, 0.35f));
            a.DiscMaterial = Lit(name + "Disc", new Color(0.2f, 0.75f, 0.95f), 0.1f);
            a.Disc = Solid(PrimitiveType.Cylinder, name + "Disc", new Vector3(start.x, 0.03f, start.z), new Vector3(0.01f, 0.015f, 0.01f), a.DiscMaterial);
            Object.DestroyImmediate(a.Disc.GetComponent<Collider>());
            Object.DestroyImmediate(a.Body.GetComponent<Collider>());
            a.Disc.GetComponent<Renderer>().shadowCastingMode = ShadowCastingMode.Off;

            var go = new GameObject(name + " input");
            a.Player = go.AddComponent<AgesPlayerInput>();
            // Edit Mode does not call OnEnable on a runtime component; this is what Play Mode would do.
            typeof(AgesPlayerInput).GetMethod("OnEnable", BindingFlags.Instance | BindingFlags.NonPublic).Invoke(a.Player, null);
            a.Player.Reader.Devices.Add(kb);
            if (pad != null) a.Player.Reader.Devices.Add(pad);
            a.Player.AddContext(context);
            a.Player.ActionEvent += c => OnAction(a, c);
            return a;
        }

        static float s_Time;

        static void OnAction(Actor a, InputActionContext c)
        {
            if (c.Action == a.Jump && c.Phase == InputPhase.Triggered)
            {
                a.Jumps++;
                if (a.Position.y <= a.Start.y + 0.01f) a.VY = 6.5f;
                Log($"{a.Name}: Jump triggered");
            }
            else if (c.Action == a.Interact)
            {
                switch (c.Phase)
                {
                    case InputPhase.Started: a.HoldStart = s_Time; Log($"{a.Name}: Interact hold started"); break;
                    case InputPhase.Triggered:
                        a.Interactions++; a.FlashUntil = s_Time + 0.7f; a.FlashRed = 0f; a.HoldStart = -1f;
                        Log($"{a.Name}: Interact triggered after {c.Elapsed:0.00}s"); break;
                    case InputPhase.Canceled:
                        a.Cancels++; a.FlashUntil = s_Time + 0.5f; a.FlashRed = 1f; a.HoldStart = -1f;
                        Log($"{a.Name}: Interact canceled at {c.Elapsed:0.00}s"); break;
                }
            }
        }

        static readonly List<string> s_Log = new List<string>();
        static void Log(string line)
        {
            s_Log.Add($"{s_Time,5:0.0}s  {line}");
            if (s_Log.Count > 6) s_Log.RemoveAt(0);
        }

        // ---- the script --------------------------------------------------------

        static bool In(float t, float a, float b) => t >= a && t < b;

        static readonly (float t, string text)[] Captions =
        {
            (0f, "Two players, each owns a keyboard. Pressed + Hold triggers, modifiers, runtime remap"),
            (3.3f, "Pressed trigger: a tap of the jump key triggers once"),
            (4f, "Hold trigger: hold E (or Enter) for 0.6 s to interact"),
            (10f, "Runtime remap: Player 1 Jump is rebound from Space to J"),
            (11f, "Space is now ignored by Player 1"),
            (12.4f, "J jumps; Player 2 is not affected by the remap"),
            (13f, "Gamepad stick: a small drift stays under the dead-zone modifier"),
            (14f, "Past the dead zone the stick drives Player 2"),
            (16f, "Release before 0.6 s: the Hold trigger cancels instead of firing"),
            (20f, "Remap reset: Space jumps again"),
        };

        static void Drive(float t, Actor p1, Actor p2, Keyboard kbA, Keyboard kbB, Gamepad pad)
        {
            var a = new List<Key>();
            var b = new List<Key>();
            var h1 = new List<string>();
            var h2 = new List<string>();
            void K(List<Key> list, List<string> names, Key k, string n) { list.Add(k); names.Add(n); }

            if (In(t, 0.5f, 2f)) K(a, h1, Key.D, "D");
            if (In(t, 2f, 3f)) K(a, h1, Key.W, "W");
            if (In(t, 3.4f, 3.6f)) K(a, h1, Key.Space, "Space");
            if (In(t, 4f, 5.2f)) K(a, h1, Key.E, "E");
            if (In(t, 7f, 7.2f)) K(a, h1, Key.Space, "Space");
            if (In(t, 8f, 9.5f)) K(a, h1, Key.A, "A");
            if (In(t, 11f, 11.2f)) K(a, h1, Key.Space, "Space");
            if (In(t, 12.5f, 12.7f)) K(a, h1, Key.J, "J");
            if (In(t, 14f, 15f)) K(a, h1, Key.S, "S");
            if (In(t, 16f, 16.4f)) K(a, h1, Key.E, "E");
            if (In(t, 21f, 21.2f)) K(a, h1, Key.Space, "Space");

            if (In(t, 1f, 2f)) K(b, h2, Key.RightArrow, "Right");
            if (In(t, 2f, 3f)) K(b, h2, Key.UpArrow, "Up");
            if (In(t, 3.5f, 3.7f)) K(b, h2, Key.RightShift, "RShift");
            if (In(t, 5f, 6f)) K(b, h2, Key.LeftArrow, "Left");
            if (In(t, 6f, 7f)) K(b, h2, Key.DownArrow, "Down");
            if (In(t, 8.5f, 8.7f)) K(b, h2, Key.RightShift, "RShift");
            if (In(t, 9f, 10.2f)) K(b, h2, Key.Enter, "Enter");

            InputSystem.QueueStateEvent(kbA, new KeyboardState(a.ToArray()));
            InputSystem.QueueStateEvent(kbB, new KeyboardState(b.ToArray()));

            var stick = Vector2.zero;
            if (In(t, 13f, 14f)) stick = new Vector2(0.1f, 0.05f);
            else if (In(t, 14f, 21f))
            {
                float mag = t < 17f ? 0.5f : 1f;
                float ang = (t - 14f) * 1.1f;
                stick = mag * new Vector2(Mathf.Cos(ang), Mathf.Sin(ang));
            }
            var state = new GamepadState { leftStick = stick };
            if (In(t, 19f, 19.2f)) { state.buttons |= 1u << (int)GamepadButton.South; h2.Add("Pad A"); }
            if (stick != Vector2.zero) h2.Add($"Pad stick {stick.magnitude:0.00}");
            InputSystem.QueueStateEvent(pad, state);

            p1.Held = string.Join(" + ", h1);
            p2.Held = string.Join(" + ", h2);

            // Remap events happen between frames, as a settings menu would do them.
            if (Crosses(t, 10f)) { p1.Player.SetRemap("Jump", 0, "keyboard/j"); p1.Binding = "J"; Log("Player 1: Jump remapped Space -> J"); }
            if (Crosses(t, 20f)) { p1.Player.ResetRemaps(); p1.Binding = "Space"; Log("Player 1: remaps reset"); }
        }

        static float s_Prev = -1f;
        static bool Crosses(float t, float at) => s_Prev < at && t >= at;

        static void Simulate(Actor a, float dt, float bound)
        {
            var move = a.Player.ReadVector2(a.Move);
            var p = a.Position;
            p.x = Mathf.Clamp(p.x + move.x * 4.5f * dt, -bound, bound);
            p.z = Mathf.Clamp(p.z + move.y * 4.5f * dt, -4.8f, 4.8f);
            a.VY -= 18f * dt;
            p.y += a.VY * dt;
            if (p.y < a.Start.y) { p.y = a.Start.y; a.VY = 0f; }
            a.Position = p;
            a.Body.transform.position = p;
            var disc = a.Disc.transform;
            disc.position = new Vector3(p.x, 0.03f, p.z);
            float r = 0f;
            Color c = new Color(0.2f, 0.75f, 0.95f);
            if (a.HoldStart >= 0f) r = Mathf.Clamp01((s_Time - a.HoldStart) / HoldSeconds);
            if (s_Time < a.FlashUntil) { r = 1f; c = a.FlashRed > 0f ? new Color(0.9f, 0.2f, 0.15f) : new Color(0.3f, 0.95f, 0.35f); }
            float d = Mathf.Max(0.01f, r * 2.4f);
            disc.localScale = new Vector3(d, 0.015f, d);
            a.DiscMaterial.SetColor("_BaseColor", c);
        }

        // ---- recording ---------------------------------------------------------

        static RenderTexture _target;
        static Texture2D _pixels;

        static void Render(Camera camera)
        {
            Canvas.ForceUpdateCanvases();
            RenderPipeline.SubmitRenderRequest(camera, new RenderPipeline.StandardRequest { destination = _target });
            RenderTexture.active = _target;
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
        }

        static void Record()
        {
            var asset = Pipeline();
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;

            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Trilight;
            RenderSettings.ambientSkyColor = new Color(0.45f, 0.55f, 0.7f);
            RenderSettings.ambientEquatorColor = new Color(0.32f, 0.34f, 0.38f);
            RenderSettings.ambientGroundColor = new Color(0.16f, 0.15f, 0.15f);

            Solid(PrimitiveType.Cube, "Floor", new Vector3(0, -0.5f, 0), new Vector3(24f, 1f, 13f), Lit("Floor", new Color(0.62f, 0.64f, 0.68f), 0.25f));
            var stone = Lit("Stone", new Color(0.72f, 0.66f, 0.55f), 0.15f);
            Solid(PrimitiveType.Cube, "Back wall", new Vector3(0, 2f, 7f), new Vector3(24f, 4f, 0.6f), stone);
            foreach (float x in new[] { -9.5f, -3f, 3f, 9.5f })
                Solid(PrimitiveType.Cube, "Pillar", new Vector3(x, 1.5f, 5.2f), new Vector3(0.9f, 3f, 0.9f), stone);
            Solid(PrimitiveType.Cube, "Step", new Vector3(0, 0.15f, -5.4f), new Vector3(8f, 0.3f, 0.8f), stone);

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.transform.rotation = Quaternion.Euler(52f, -32f, 0f);
            sun.intensity = 1.6f;
            sun.color = new Color(1f, 0.96f, 0.88f);
            sun.shadows = LightShadows.Soft;
            sun.shadowStrength = 1f;

            var cam = new GameObject("Camera").AddComponent<Camera>();
            cam.fieldOfView = 40f;
            cam.aspect = Width / (float)Height;
            cam.nearClipPlane = 0.3f;
            cam.farClipPlane = 80f;
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = new Color(0.42f, 0.58f, 0.78f);
            cam.transform.position = new Vector3(0f, 9.5f, -13f);
            cam.transform.LookAt(new Vector3(0f, 0.6f, 0.4f));
            var data = cam.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            data.renderShadows = true;

            // HUD: a world-space canvas pinned in front of the camera.
            var canvasGo = new GameObject("HUD", typeof(Canvas));
            var canvas = canvasGo.GetComponent<Canvas>();
            canvas.renderMode = RenderMode.WorldSpace;
            canvasGo.transform.SetParent(cam.transform, false);
            float dist = 5f;
            float scale = 2f * dist * Mathf.Tan(cam.fieldOfView * 0.5f * Mathf.Deg2Rad) / Height;
            ((RectTransform)canvasGo.transform).sizeDelta = new Vector2(Width, Height);
            canvasGo.transform.localPosition = new Vector3(0, 0, dist);
            canvasGo.transform.localScale = Vector3.one * scale;
            Panel(canvasGo.transform, "Top", new Vector2(0, 0), new Vector2(Width, 76), new Color(0, 0, 0, 0.55f));
            var caption = Label(canvasGo.transform, "Caption", new Vector2(30, -14), new Vector2(Width - 60, 50), 38, TextAnchor.UpperLeft, Color.white);
            Panel(canvasGo.transform, "Bottom", new Vector2(0, -650), new Vector2(Width, 430), new Color(0, 0, 0, 0.66f));
            var hud1 = Label(canvasGo.transform, "P1", new Vector2(30, -670), new Vector2(900, 150), 30, TextAnchor.UpperLeft, new Color(0.55f, 0.8f, 1f));
            var hud2 = Label(canvasGo.transform, "P2", new Vector2(30, -790), new Vector2(900, 150), 30, TextAnchor.UpperLeft, new Color(1f, 0.72f, 0.4f));
            var log = Label(canvasGo.transform, "Log", new Vector2(1010, -670), new Vector2(880, 280), 28, TextAnchor.UpperLeft, new Color(0.9f, 0.95f, 0.9f));

            // Devices and assets.
            var kbA = InputSystem.AddDevice<Keyboard>("Player 1 keyboard");
            var kbB = InputSystem.AddDevice<Keyboard>("Player 2 keyboard");
            var pad = InputSystem.AddDevice<Gamepad>("Player 2 gamepad");

            var move = Action("Move", InputValueType.Axis2D);
            move.accumulation = InputAccumulation.Sum;
            var jump = Action("Jump", InputValueType.Bool);
            jump.triggers.Add(new PressedTrigger());
            var interact = Action("Interact", InputValueType.Bool);
            interact.triggers.Add(new HoldTrigger { holdSeconds = HoldSeconds, oneShot = true });

            var ctx1 = ScriptableObject.CreateInstance<AgesInputContext>();
            ctx1.name = "Player 1";
            ctx1.mappings = new List<InputKeyMapping>
            {
                Map(move, "keyboard/w", "Forward", new SwizzleModifier()),
                Map(move, "keyboard/s", "Back", new SwizzleModifier(), new NegateModifier()),
                Map(move, "keyboard/a", "Left", new NegateModifier()),
                Map(move, "keyboard/d", "Right"),
                Map(jump, "keyboard/space", "Jump"),
                Map(interact, "keyboard/e", "Interact"),
            };
            var ctx2 = ScriptableObject.CreateInstance<AgesInputContext>();
            ctx2.name = "Player 2";
            ctx2.mappings = new List<InputKeyMapping>
            {
                Map(move, "keyboard/upArrow", "Forward", new SwizzleModifier()),
                Map(move, "keyboard/downArrow", "Back", new SwizzleModifier(), new NegateModifier()),
                Map(move, "keyboard/leftArrow", "Left", new NegateModifier()),
                Map(move, "keyboard/rightArrow", "Right"),
                Map(move, "gamepad/leftStick", "", new DeadZoneModifier()),
                Map(jump, "keyboard/rightShift", "Jump"),
                Map(jump, "gamepad/buttonSouth", "Jump"),
                Map(interact, "keyboard/enter", "Interact"),
            };

            var p1 = MakeActor("Player 1", new Color(0.2f, 0.45f, 0.95f), new Vector3(-4f, 1f, -1f), kbA, ctx1, null);
            var p2 = MakeActor("Player 2", new Color(0.95f, 0.5f, 0.15f), new Vector3(4f, 1f, -1f), kbB, ctx2, pad);
            foreach (var p in new[] { p1, p2 }) { p.Move = move; p.Jump = jump; p.Interact = interact; }
            p1.Binding = "Space"; p2.Binding = "Right Shift / Pad A";

            // Prove the Input System delivers state before relying on it.
            InputSystem.QueueStateEvent(kbA, new KeyboardState(Key.Space));
            InputSystem.Update();
            bool delivered = kbA.spaceKey.isPressed;
            InputSystem.QueueStateEvent(kbA, new KeyboardState());
            InputSystem.Update();
            Check("input.devices_deliver", delivered && !kbA.spaceKey.isPressed, "queued state reaches the controls in Edit Mode");
            AgesInputSystem.Tick(1f / Fps);
            p1.Jumps = p2.Jumps = 0;
            s_Log.Clear();

            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/InputDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            Debug.Log($"AGES-INFO gpu {SystemInfo.graphicsDeviceName} {SystemInfo.graphicsDeviceType}");

            for (int i = 0; i < 6; i++) Render(cam);
            Time.timeScale = 1f;
            var stills = new Dictionary<int, string>();
            foreach (var (t, n) in new (float, string)[] { (2.5f, "a"), (4.9f, "b"), (9.7f, "c"), (12.7f, "d"), (16.0f, "e"), (20.5f, "f") })
                stills[Mathf.RoundToInt(t * Fps)] = n;

            Vector3 driftStart = default, driftEnd = default;
            int frames = Fps * Seconds;
            for (int f = 0; f < frames; f++)
            {
                float t = f / (float)Fps;
                s_Time = t;
                if (f == 13 * Fps) driftStart = p2.Position;
                Drive(t, p1, p2, kbA, kbB, pad);
                s_Prev = t;
                InputSystem.Update();
                AgesInputSystem.Tick(1f / Fps);
                if (f == 14 * Fps - 1) driftEnd = p2.Position;
                Simulate(p1, 1f / Fps, 9.5f);
                Simulate(p2, 1f / Fps, 9.5f);

                string cap = "";
                foreach (var (ct, text) in Captions) if (t >= ct) cap = text;
                caption.text = cap;
                hud1.text = $"PLAYER 1   keyboard: WASD move, Jump = {p1.Binding}, hold E interact\n" +
                            $"move ({p1.Player.ReadVector2(move).x:0.0}, {p1.Player.ReadVector2(move).y:0.0})   jumps {p1.Jumps}   interactions {p1.Interactions}   canceled {p1.Cancels}\n" +
                            $"keys held: {(p1.Held.Length == 0 ? "-" : p1.Held)}";
                hud2.text = $"PLAYER 2   keyboard: arrows move, Jump = {p2.Binding}, hold Enter, plus gamepad stick\n" +
                            $"move ({p2.Player.ReadVector2(move).x:0.0}, {p2.Player.ReadVector2(move).y:0.0})   jumps {p2.Jumps}   interactions {p2.Interactions}   canceled {p2.Cancels}\n" +
                            $"input held: {(p2.Held.Length == 0 ? "-" : p2.Held)}";
                var sb = new StringBuilder("EVENTS FROM THE LIBRARY\n");
                foreach (var l in s_Log) sb.AppendLine(l);
                log.text = sb.ToString();

                Render(cam);
                File.WriteAllBytes($"{output}/video/frame_{f:D5}.png", _pixels.EncodeToPNG());
                if (stills.TryGetValue(f, out var sn)) File.WriteAllBytes($"{output}/stills/still_{sn}.png", _pixels.EncodeToPNG());
            }

            Check("input.p1_events", p1.Jumps == 4 && p1.Interactions == 1 && p1.Cancels == 1, $"jumps {p1.Jumps} (want 4: Space, Space, J, Space; the remapped Space is ignored), interactions {p1.Interactions} (want 1), canceled {p1.Cancels} (want 1)");
            Check("input.p2_events", p2.Jumps == 3 && p2.Interactions == 1, $"jumps {p2.Jumps} (want 3), interactions {p2.Interactions} (want 1)");
            Check("input.deadzone", (driftEnd - driftStart).magnitude < 0.01f, $"drift 0.1 moved Player 2 by {(driftEnd - driftStart).magnitude:0.000}");
            Check("input.stick_moves", p2.Position.magnitude > 0.5f && p2.Position != p2.Start, $"Player 2 at {p2.Position}");

            foreach (var p in new[] { p1, p2 })
            {
                typeof(AgesPlayerInput).GetMethod("OnDisable", BindingFlags.Instance | BindingFlags.NonPublic).Invoke(p.Player, null);
            }
            InputSystem.RemoveDevice(kbA); InputSystem.RemoveDevice(kbB); InputSystem.RemoveDevice(pad);
        }
    }
}
