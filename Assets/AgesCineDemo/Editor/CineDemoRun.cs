// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): package checks, a test scene, play-mode frames, window captures.
//   -executeMethod Ages.Cine.Demo.Editor.CineDemoRun.Run
using System;
using System.IO;
using System.Reflection;
using Ages.Cine.Tests;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Cine.Demo.Editor
{
    public static class CineDemoRun
    {
        const string Folder = "Assets/AgesCineDemo/";
        const int Tps = 24000;

        public static void Run()
        {
            try
            {
                int failures = CineValidator.RunChecks();
                Debug.Log(failures == 0 ? "AGES-PASS cine.package_checks" : $"AGES-FAIL cine.package_checks | {failures} failed");
                SessionState.SetInt("Ages.Cine.Demo.Failures", failures);
                var asset = Pipeline();
                GraphicsSettings.defaultRenderPipeline = asset;
                QualitySettings.renderPipeline = asset;
                BuildScene();
                _started = DateTime.UtcNow;
                EditorApplication.update -= Pump;
                EditorApplication.update += Pump;
                EditorApplication.EnterPlaymode();
            }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL cine.demo.setup | " + e);
                EditorApplication.Exit(1);
            }
        }

        static DateTime _started;

        // A batch editor does not tick the player loop by itself; also a watchdog.
        static void Pump()
        {
            if (EditorApplication.isPlaying) EditorApplication.QueuePlayerLoopUpdate();
            if ((DateTime.UtcNow - _started).TotalMinutes > 20)
            {
                Debug.LogError("AGES-FAIL cine.demo.watchdog | run took more than 20 minutes");
                EditorApplication.Exit(1);
            }
        }

        static UniversalRenderPipelineAsset Pipeline()
        {
            AssetDatabase.DeleteAsset(Folder + "DemoURP.asset");
            AssetDatabase.DeleteAsset(Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.renderingMode = RenderingMode.ForwardPlus;
            data.rendererFeatures.Clear();
            EditorUtility.SetDirty(data);

            var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var so = new SerializedObject(asset);
            void Set(string name, Action<SerializedProperty> write)
            {
                var p = so.FindProperty(name);
                if (p == null) Debug.LogWarning("AGES-WARN cine.demo missing URP property " + name);
                else write(p);
            }
            so.FindProperty("m_RendererDataList").arraySize = 1;
            so.FindProperty("m_RendererDataList").GetArrayElementAtIndex(0).objectReferenceValue = data;
            so.FindProperty("m_DefaultRendererIndex").intValue = 0;
            Set("m_MainLightShadowmapResolution", p => p.intValue = 4096);
            Set("m_ShadowCascadeCount", p => p.intValue = 4);
            Set("m_ShadowDistance", p => p.floatValue = 45f);
            Set("m_Cascade4Split", p => p.vector3Value = new Vector3(0.08f, 0.22f, 0.5f));
            Set("m_SoftShadowsSupported", p => p.boolValue = true);
            Set("m_SoftShadowQuality", p => p.intValue = 3);
            Set("m_AdditionalLightShadowsSupported", p => p.boolValue = true);
            Set("m_AdditionalLightsShadowmapResolution", p => p.intValue = 8192);
            Set("m_AdditionalLightsShadowResolutionTierHigh", p => p.intValue = 2048);
            Set("m_MSAA", p => p.intValue = 1);
            so.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            return asset;
        }

        static Material Lit(string name, Color color, float smooth)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smooth);
            m.EnableKeyword("_EMISSION");
            AssetDatabase.CreateAsset(m, Folder + name + ".mat");
            return m;
        }

        static GameObject Solid(string name, PrimitiveType type, Vector3 pos, Vector3 scale, Material m)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.position = pos;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = m;
            return go;
        }

        static CineKey Key(double seconds, double value, CineInterpolation i = CineInterpolation.Cubic) =>
            new CineKey { tick = (int)(seconds * Tps), value = value, interpolation = i, tangent = CineTangent.Auto };

        static CineChannel Curve(params CineKey[] keys)
        {
            var c = new CineChannel { hasDefault = true, defaultValue = keys[0].value };
            c.keys.AddRange(keys);
            return c;
        }

        static CineChannel Flat(double v, double at = 0) => Curve(Key(at, v, CineInterpolation.Linear));

        static CinematicSequence Sequence()
        {
            var seq = ScriptableObject.CreateInstance<CinematicSequence>();
            seq.name = "CineDemoSequence";
            seq.endTick = 27 * Tps;
            foreach (var n in new[] { "Hero", "Lamp", "Pillar", "WideCam", "CloseCam" })
                seq.bindings.Add(new CineBinding { name = n, parent = -1 });
            int end = 27 * Tps;

            // The hero walks a square with eased corners, spins and breathes.
            var hero = new CineTrack { type = CineTrackType.Transform, binding = 0 };
            var s = new CineSection { endTick = end };
            double[][] path = { new[] { 0.0, -6, -3 }, new[] { 5.0, 6, -3 }, new[] { 10.0, 6, 4 }, new[] { 15.0, -6, 4 }, new[] { 20.0, -6, -3 }, new[] { 27.0, 0, 0.5 } };
            CineKey[] Axis(int a) { var k = new CineKey[path.Length]; for (int i = 0; i < k.Length; i++) k[i] = Key(path[i][0], a == 1 ? 0.5 : path[i][a == 0 ? 1 : 2]); return k; }
            s.channels.Add(Curve(Axis(0)));                                   // x
            s.channels.Add(Flat(0.5));                                        // y
            s.channels.Add(Curve(Axis(2)));                                   // z
            s.channels.Add(Flat(0)); s.channels.Add(Curve(Key(0, 0, CineInterpolation.Linear), Key(26, 720, CineInterpolation.Linear))); s.channels.Add(Flat(0));
            s.channels.Add(Curve(Key(0, 1), Key(6, 1.5), Key(13, 1), Key(20, 1.5), Key(26, 1)));
            s.channels.Add(Curve(Key(0, 1), Key(6, 0.7), Key(13, 1), Key(20, 0.7), Key(26, 1)));
            s.channels.Add(Curve(Key(0, 1), Key(6, 1.5), Key(13, 1), Key(20, 1.5), Key(26, 1)));
            hero.sections.Add(s);
            seq.tracks.Add(hero);

            var glow = new CineTrack { type = CineTrackType.Float, binding = 1, propertyName = "glow" };
            var gs = new CineSection { endTick = end };
            gs.channels.Add(Curve(Key(0, 0.5), Key(3.5, 9), Key(7, 0.5), Key(10.5, 9), Key(14, 0.5), Key(17.5, 9), Key(21, 0.5), Key(24, 9), Key(27, 2)));
            glow.sections.Add(gs);
            seq.tracks.Add(glow);

            var pillar = new CineTrack { type = CineTrackType.Activation, binding = 2 };
            var ps = new CineSection { endTick = end };
            ps.startTick = 6 * Tps; // no channels: in range means active
            pillar.sections.Add(ps);
            seq.tracks.Add(pillar);

            var cuts = new CineTrack { type = CineTrackType.CameraCut };
            cuts.sections.Add(new CineSection { startTick = 0, endTick = 12 * Tps, cameraBinding = 3 });
            cuts.sections.Add(new CineSection { startTick = 12 * Tps, endTick = 20 * Tps, cameraBinding = 4 });
            cuts.sections.Add(new CineSection { startTick = 20 * Tps, endTick = end, cameraBinding = 3 });
            seq.tracks.Add(cuts);

            var events = new CineTrack { type = CineTrackType.Event };
            var es = new CineSection { endTick = end };
            foreach (var t in new[] { 3, 9, 15 }) es.events.Add(new CineEventKey { tick = t * Tps, eventName = "beat" });
            events.sections.Add(es);
            seq.tracks.Add(events);
            return seq;
        }

        static Camera Cam(string name, Vector3 pos, Vector3 look, float fov, bool main)
        {
            var go = new GameObject(name);
            if (main) go.tag = "MainCamera";
            go.transform.position = pos;
            go.transform.LookAt(look);
            var cam = go.AddComponent<Camera>();
            cam.fieldOfView = fov;
            cam.allowHDR = true;
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = new Color(0.12f, 0.14f, 0.18f);
            var data = cam.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            data.renderShadows = true;
            cam.enabled = main;
            return cam;
        }

        static void BuildScene()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.28f, 0.3f, 0.36f);
            RenderSettings.skybox = null;

            var floorM = Lit("Floor", new Color(0.62f, 0.6f, 0.56f), 0.3f);
            var wallM = Lit("Wall", new Color(0.45f, 0.5f, 0.62f), 0.2f);
            var heroM = Lit("Hero", new Color(0.85f, 0.2f, 0.15f), 0.6f);
            var pillarM = Lit("Pillar", new Color(0.9f, 0.85f, 0.7f), 0.4f);
            var bulbM = Lit("Bulb", new Color(1f, 0.9f, 0.6f), 0.5f);
            var beaconM = Lit("Beacon", new Color(0.2f, 0.7f, 0.9f), 0.5f);

            Solid("Floor", PrimitiveType.Cube, new Vector3(0, -0.5f, 0), new Vector3(30, 1, 22), floorM);
            Solid("BackWall", PrimitiveType.Cube, new Vector3(0, 3, 11.25f), new Vector3(30, 6, 0.5f), wallM);
            Solid("SideWall", PrimitiveType.Cube, new Vector3(-14.75f, 3, 0), new Vector3(0.5f, 6, 22), wallM);
            var hero = Solid("Hero", PrimitiveType.Cube, new Vector3(-6, 0.5f, -3), Vector3.one, heroM);
            var pillar = Solid("Pillar", PrimitiveType.Cylinder, new Vector3(0, 2, 6), new Vector3(1.4f, 2, 1.4f), pillarM);
            pillar.SetActive(false); // the activation section turns it on at 6 s
            var beacon = Solid("Beacon", PrimitiveType.Sphere, new Vector3(9, 0.6f, 6), Vector3.one, beaconM);
            Solid("Block", PrimitiveType.Cube, new Vector3(-9, 1, 2), new Vector3(2, 2, 2), wallM);

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.color = new Color(1f, 0.95f, 0.85f);
            sun.intensity = 1.4f;
            sun.shadows = LightShadows.Soft;
            sun.shadowStrength = 1f;
            sun.transform.rotation = Quaternion.Euler(48f, -35f, 0f);

            var lampRoot = new GameObject("Lamp");
            lampRoot.transform.position = new Vector3(3, 3f, 0);
            var lamp = lampRoot.AddComponent<Light>();
            lamp.type = LightType.Point;
            lamp.range = 14f;
            lamp.color = new Color(1f, 0.78f, 0.45f);
            lamp.intensity = 0.5f;
            lamp.shadows = LightShadows.Soft;
            var bulb = Solid("Bulb", PrimitiveType.Sphere, lampRoot.transform.position, Vector3.one * 0.5f, bulbM);
            bulb.transform.SetParent(lampRoot.transform, true);
            Object.DestroyImmediate(bulb.GetComponent<Collider>());
            var lampTarget = lampRoot.AddComponent<CineLamp>();
            lampTarget.lamp = lamp;
            lampTarget.bulb = bulb.GetComponent<Renderer>();

            var wide = Cam("WideCam", new Vector3(0, 9f, -16f), new Vector3(0, 0.5f, 1f), 48f, true);
            var close = Cam("CloseCam", new Vector3(-10.5f, 3.2f, -8f), new Vector3(-3f, 0.5f, 0f), 40f, false);

            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AssetDatabase.CreateAsset(profile, Folder + "DemoVolume.asset");
            var tone = profile.Add<UnityEngine.Rendering.Universal.Tonemapping>(true);
            tone.mode.value = TonemappingMode.ACES;
            AssetDatabase.AddObjectToAsset(tone, profile);
            new GameObject("Volume").AddComponent<Volume>().sharedProfile = profile;

            var seq = Sequence();
            AssetDatabase.DeleteAsset(Folder + "CineDemoSequence.asset");
            AssetDatabase.CreateAsset(seq, Folder + "CineDemoSequence.asset");

            var playerGo = new GameObject("Cinematic Player");
            var player = playerGo.AddComponent<CinematicPlayer>();
            player.sequence = seq;
            player.holdOnFinish = true;
            foreach (var (n, g) in new[] { ("Hero", hero), ("Lamp", lampRoot), ("Pillar", pillar), ("WideCam", wide.gameObject), ("CloseCam", close.gameObject) })
                player.bindings.Add(new CinematicPlayer.Binding { name = n, target = g });

            var rec = playerGo.AddComponent<CineDemoRecorder>();
            rec.player = player; rec.hero = hero; rec.pillar = pillar; rec.beacon = beacon;
            rec.wide = wide; rec.close = close; rec.lamp = lamp;
            rec.output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/CineDemo/video");
            if (Directory.Exists(rec.output)) Directory.Delete(rec.output, true);

            EditorSceneManager.SaveScene(scene, Folder + "CineDemo.unity");
        }
    }

    /// <summary>After the frames: capture the editor windows (the capture exits the editor), else exit.</summary>
    public static class CineDemoHandOff
    {
        public static void Finish()
        {
            int failures = SessionState.GetInt("Ages.Cine.Demo.Failures", 1);
            Debug.Log($"AGES-DONE cine.demo | {failures} failures, capturing windows");
            try
            {
                SessionState.SetBool("Ages.Capture.Failed", false);
                SessionState.SetBool("Ages.Capture.Pending", true);
                var type = Type.GetType("Ages.EditorKit.AgesWindowCapture, Ages.EditorKit");
                type.GetMethod("Hook", BindingFlags.Static | BindingFlags.NonPublic).Invoke(null, null);
            }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL cine.demo.capture | " + e);
                EditorApplication.Exit(1);
            }
        }
    }
}
