// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): builds a blocky character, procedural clips and two graphs,
// cooks them with the native library, checks them, then renders stills and video frames
// under Library/AnimGraphDemo/.
//   -executeMethod Ages.AnimGraph.Demo.AnimGraphDemoRun.Run
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.AnimGraph;
using Ages.AnimGraph.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace Ages.AnimGraph.Demo
{
    public static class AnimGraphDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 28;
        const string Folder = "Assets/AgesAnimGraphDemo/";
        const float WalkSpeed = 1.7f, RunSpeed = 4.6f;
        static int _failures;

        static void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS {name} | {detail}");
            else { _failures++; Debug.LogError($"AGES-FAIL {name} | {detail}"); }
        }

        /// <summary>Builds the demo assets and runs every check except the video recording. Returns the failure count;
        /// the EditMode test calls it.</summary>
        public static int RunChecks()
        {
            _failures = 0;
            Directory.CreateDirectory(Folder);
            Validate(Build());
            return _failures;
        }

        public static void Run()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            try
            {
                Directory.CreateDirectory(Folder);
                var assets = Build();
                Validate(assets);
                if (_failures == 0) Record(assets);
            }
            catch (Exception e) { Check("animgraph.demo", false, e.ToString()); }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE animgraph | {_failures} failures");
            EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        sealed class Assets
        {
            public GameObject prefab;
            public AgesSkeleton skeleton;
            public AgesClip idle, walk, run;
            public AgesBlendSpace space;
            public AgesAnimGraph machineGraph, spaceGraph;
        }

        // ---- character ------------------------------------------------------------------------

        static Material Lit(string name, Color color)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", 0.25f);
            AssetDatabase.CreateAsset(m, Folder + name + ".mat");
            return m;
        }

        static Transform Bone(Transform parent, string name, Vector3 at, Material m, Vector3 partCenter, Vector3 partSize)
        {
            var bone = new GameObject(name).transform;
            bone.SetParent(parent, false);
            bone.localPosition = at;
            // Renderers sit on a child with no children, which the skeleton cook does not treat as a bone.
            var part = GameObject.CreatePrimitive(PrimitiveType.Cube);
            UnityEngine.Object.DestroyImmediate(part.GetComponent<Collider>());
            part.name = "mesh";
            part.transform.SetParent(bone, false);
            part.transform.localPosition = partCenter;
            part.transform.localScale = partSize;
            part.GetComponent<Renderer>().sharedMaterial = m;
            return bone;
        }

        static GameObject Character(Material body, Material limb, Material head)
        {
            var root = new GameObject("Character");
            var pelvis = Bone(root.transform, "Pelvis", new Vector3(0f, 0.95f, 0f), body, new Vector3(0f, 0.05f, 0f), new Vector3(0.34f, 0.18f, 0.2f));
            var chest = Bone(Bone(pelvis, "Spine", new Vector3(0f, 0.1f, 0f), body, new Vector3(0f, 0.12f, 0f), new Vector3(0.3f, 0.24f, 0.18f)),
                             "Chest", new Vector3(0f, 0.25f, 0f), body, new Vector3(0f, 0.12f, 0f), new Vector3(0.38f, 0.3f, 0.2f));
            Bone(chest, "Head", new Vector3(0f, 0.34f, 0f), head, new Vector3(0f, 0.12f, 0f), new Vector3(0.2f, 0.24f, 0.22f));
            foreach (var side in new[] { ("L", -1f), ("R", 1f) })
            {
                var upperArm = Bone(chest, "UpperArm" + side.Item1, new Vector3(0.25f * side.Item2, 0.27f, 0f), limb, new Vector3(0f, -0.14f, 0f), new Vector3(0.1f, 0.3f, 0.1f));
                Bone(upperArm, "LowerArm" + side.Item1, new Vector3(0f, -0.3f, 0f), head, new Vector3(0f, -0.13f, 0f), new Vector3(0.085f, 0.27f, 0.085f));
                var thigh = Bone(pelvis, "Thigh" + side.Item1, new Vector3(0.1f * side.Item2, -0.05f, 0f), limb, new Vector3(0f, -0.22f, 0f), new Vector3(0.14f, 0.46f, 0.14f));
                var shin = Bone(thigh, "Shin" + side.Item1, new Vector3(0f, -0.45f, 0f), limb, new Vector3(0f, -0.21f, 0f), new Vector3(0.11f, 0.44f, 0.11f));
                Bone(shin, "Foot" + side.Item1, new Vector3(0f, -0.44f, 0f), body, new Vector3(0f, -0.03f, 0.07f), new Vector3(0.12f, 0.07f, 0.28f));
            }
            return root;
        }

        // ---- clips ----------------------------------------------------------------------------

        static AgesClip MakeClip(string name, float length, Action<Dictionary<(string, string), AnimationCurve>, Func<float, float>> fill, AgesSkeleton skeleton)
        {
            var curves = new Dictionary<(string, string), AnimationCurve>();
            fill(curves, null);
            var clip = new AnimationClip { name = name, frameRate = 30f };
            foreach (var kv in curves)
                clip.SetCurve(kv.Key.Item1, typeof(Transform), kv.Key.Item2, kv.Value);
            var settings = AnimationUtility.GetAnimationClipSettings(clip);
            settings.loopTime = true;
            AnimationUtility.SetAnimationClipSettings(clip, settings);
            AssetDatabase.CreateAsset(clip, Folder + name + ".anim");
            var asset = ScriptableObject.CreateInstance<AgesClip>();
            asset.source = clip;
            asset.skeleton = skeleton;
            asset.sampleRate = 30f;
            asset.rootMotion = AgesRootMotionMode.InPlace;
            asset.compression = AgesClipCompression.Raw;
            AssetDatabase.CreateAsset(asset, Folder + name + ".asset");
            return asset;
        }

        const string PelvisPath = "Pelvis", ChestPath = "Pelvis/Spine/Chest";
        static string Path2(string a, string b) => a + "/" + b;

        static void Key(Dictionary<(string, string), AnimationCurve> c, string path, string prop, float length, Func<float, float> f, int steps = 24)
        {
            var curve = new AnimationCurve();
            for (int i = 0; i <= steps; i++)
            {
                float t = length * i / steps;
                curve.AddKey(new Keyframe(t, f(i == steps ? 0f : t / length)));
            }
            // Same value at both ends so the loop is seamless.
            curve.MoveKey(steps, new Keyframe(length, curve.keys[0].value));
            for (int i = 0; i < curve.length; i++) curve.SmoothTangents(i, 0f);
            c[(path, prop)] = curve;
        }

        static void Gait(Dictionary<(string, string), AnimationCurve> c, float length, float thigh, float knee, float arm, float elbow, float lean, float bob, float spread)
        {
            const float Tau = Mathf.PI * 2f;
            foreach (var (side, sign) in new[] { ("L", 1f), ("R", -1f) })
            {
                string thighPath = Path2(PelvisPath, "Thigh" + side);
                string shinPath = Path2(thighPath, "Shin" + side);
                string armPath = Path2(ChestPath, "UpperArm" + side);
                float phase = sign > 0 ? 0f : 0.5f;
                Key(c, thighPath, "localEulerAnglesRaw.x", length, p => -thigh * Mathf.Sin(Tau * (p + phase)));
                Key(c, shinPath, "localEulerAnglesRaw.x", length, p => knee * Mathf.Max(0f, Mathf.Cos(Tau * (p + phase))) + 3f);
                Key(c, armPath, "localEulerAnglesRaw.x", length, p => arm * Mathf.Sin(Tau * (p + phase)));
                Key(c, Path2(armPath, "LowerArm" + side), "localEulerAnglesRaw.x", length, p => -(elbow + 0.3f * elbow * Mathf.Sin(Tau * (p + phase))));
                Key(c, armPath, "localEulerAnglesRaw.z", length, p => -sign * spread);
            }
            Key(c, ChestPath, "localEulerAnglesRaw.x", length, p => lean + 0.5f * lean * Mathf.Sin(2f * Tau * p));
            Key(c, PelvisPath, "localPosition.y", length, p => 0.95f - bob * Mathf.Abs(Mathf.Sin(Tau * p * 2f - 0.6f)) + bob * 0.5f);
        }

        // ---- graphs ---------------------------------------------------------------------------

        static AgesAnimGraph.Node ClipNode(AgesClip clip) =>
            new AgesAnimGraph.Node { kind = AgesAnimGraph.NodeKind.Clip, flags = AgesAnimGraph.NodeFlags.Loop, clip = clip, values = new Vector4(1f, 0f, 0f, 0f) };

        static AgesAnimGraph.Transition Go(int to, string parameter, AgesAnimGraph.Op op, float value, float duration = 0.3f)
        {
            var t = new AgesAnimGraph.Transition { toState = to, duration = duration };
            t.conditions.Add(new AgesAnimGraph.Condition { kind = AgesAnimGraph.ConditionKind.Parameter, op = op, parameter = parameter, value = value });
            return t;
        }

        static Assets Build()
        {
            var a = new Assets();
            var body = Lit("Body", new Color(0.2f, 0.45f, 0.8f));
            var limb = Lit("Limb", new Color(0.15f, 0.3f, 0.6f));
            var skin = Lit("Skin", new Color(0.9f, 0.7f, 0.55f));
            var model = Character(body, limb, skin);
            a.prefab = PrefabUtility.SaveAsPrefabAsset(model, Folder + "Character.prefab");
            UnityEngine.Object.DestroyImmediate(model);

            a.skeleton = ScriptableObject.CreateInstance<AgesSkeleton>();
            a.skeleton.source = a.prefab;
            AssetDatabase.CreateAsset(a.skeleton, Folder + "Skeleton.asset");
            Check("animgraph.cook_skeleton", AgesCooker.Cook(a.skeleton) && a.skeleton.BoneCount > 10, $"{a.skeleton.BoneCount} bones, id {a.skeleton.Id:x}");

            a.idle = MakeClip("Idle", 2f, (c, _) =>
            {
                const float Tau = Mathf.PI * 2f;
                Key(c, ChestPath, "localEulerAnglesRaw.x", 2f, p => 2f * Mathf.Sin(Tau * p));
                foreach (var (side, sign) in new[] { ("L", 1f), ("R", -1f) })
                    Key(c, Path2(ChestPath, "UpperArm" + side), "localEulerAnglesRaw.z", 2f, p => -sign * (6f + 1.5f * Mathf.Sin(Tau * p)));
            }, a.skeleton);
            a.walk = MakeClip("Walk", 1f, (c, _) => Gait(c, 1f, 26f, 40f, 24f, 14f, 3f, 0.025f, 5f), a.skeleton);
            a.run = MakeClip("Run", 0.6f, (c, _) => Gait(c, 0.6f, 48f, 75f, 55f, 75f, 14f, 0.06f, 8f), a.skeleton);
            foreach (var clip in new[] { a.idle, a.walk, a.run })
                Check("animgraph.cook_clip_" + clip.name, AgesCooker.Cook(clip), $"{clip.name} {clip.Duration:0.00} s, {clip.FrameCount} frames");

            // Graph A: idle / walk / run state machine driven by "speed".
            var g = ScriptableObject.CreateInstance<AgesAnimGraph>();
            g.skeleton = a.skeleton;
            g.parameters.Add(new AgesAnimGraph.Parameter { name = "speed", type = AgesAnimGraph.ParamType.Float });
            g.nodes.Add(ClipNode(a.idle));
            g.nodes.Add(ClipNode(a.walk));
            g.nodes.Add(ClipNode(a.run));
            g.nodes.Add(new AgesAnimGraph.Node { kind = AgesAnimGraph.NodeKind.StateMachine, machine = 0 });
            g.nodes.Add(new AgesAnimGraph.Node { kind = AgesAnimGraph.NodeKind.Output, inputs = new[] { 3 } });
            var machine = new AgesAnimGraph.Machine { name = "Locomotion" };
            machine.states.Add(new AgesAnimGraph.State { name = "idle", outputNode = 0 });
            machine.states.Add(new AgesAnimGraph.State { name = "walk", outputNode = 1 });
            machine.states.Add(new AgesAnimGraph.State { name = "run", outputNode = 2 });
            machine.states[0].transitions.Add(Go(1, "speed", AgesAnimGraph.Op.Greater, 0.5f));
            machine.states[1].transitions.Add(Go(0, "speed", AgesAnimGraph.Op.Less, 0.5f));
            machine.states[1].transitions.Add(Go(2, "speed", AgesAnimGraph.Op.Greater, 3f));
            machine.states[2].transitions.Add(Go(1, "speed", AgesAnimGraph.Op.Less, 3f));
            g.machines.Add(machine);
            AssetDatabase.CreateAsset(g, Folder + "LocomotionMachine.asset");
            a.machineGraph = g;

            // Graph B: the same clips on one blend-space axis.
            a.space = ScriptableObject.CreateInstance<AgesBlendSpace>();
            a.space.skeleton = a.skeleton;
            a.space.dimensions = 1;
            a.space.axisX = new AgesBlendSpace.Axis { label = "Speed", min = 0f, max = RunSpeed, smoothingTime = 0.15f };
            a.space.axisY = new AgesBlendSpace.Axis { label = "Unused", min = 0f, max = 1f };
            a.space.samples.Add(new AgesBlendSpace.Sample { clip = a.idle, position = new Vector2(0f, 0f), rate = 1f });
            a.space.samples.Add(new AgesBlendSpace.Sample { clip = a.walk, position = new Vector2(WalkSpeed, 0f), rate = 1f });
            a.space.samples.Add(new AgesBlendSpace.Sample { clip = a.run, position = new Vector2(RunSpeed, 0f), rate = 1f });
            AssetDatabase.CreateAsset(a.space, Folder + "SpeedSpace.asset");
            var h = ScriptableObject.CreateInstance<AgesAnimGraph>();
            h.skeleton = a.skeleton;
            h.parameters.Add(new AgesAnimGraph.Parameter { name = "speed", type = AgesAnimGraph.ParamType.Float });
            h.nodes.Add(new AgesAnimGraph.Node
            {
                kind = AgesAnimGraph.NodeKind.BlendSpace, flags = AgesAnimGraph.NodeFlags.Loop,
                blendSpace = a.space, parameters = new[] { "speed" }, values = new Vector4(0f, 0f, 1f, 0f),
            });
            h.nodes.Add(new AgesAnimGraph.Node { kind = AgesAnimGraph.NodeKind.Output, inputs = new[] { 0 } });
            AssetDatabase.CreateAsset(h, Folder + "SpeedSpaceGraph.asset");
            a.spaceGraph = h;

            Check("animgraph.cook_blend_space", AgesGraphCooker.Cook(a.space), $"{a.space.CookError}");
            Check("animgraph.cook_graphs", AgesGraphCooker.Cook(a.machineGraph) && AgesGraphCooker.Cook(a.spaceGraph),
                  $"{a.machineGraph.CookError} {a.spaceGraph.CookError}");
            AssetDatabase.SaveAssets();
            // A scene change unloads unreferenced assets; the demo holds these in C# fields.
            foreach (UnityEngine.Object o in new UnityEngine.Object[] { a.prefab, a.skeleton, a.idle, a.walk, a.run, a.idle.source, a.walk.source, a.run.source, a.space, a.machineGraph, a.spaceGraph })
                o.hideFlags |= HideFlags.DontUnloadUnusedAsset;
            return a;
        }

        // ---- scene ----------------------------------------------------------------------------

        sealed class Actor
        {
            public GameObject go;
            public AgesGraphAnimator animator;
            public TextMesh label;
            public float angle, speed, radius;
        }

        static Camera _camera;

        static Actor Spawn(Assets a, AgesAnimGraph graph, float radius, float angle)
        {
            var go = (GameObject)PrefabUtility.InstantiatePrefab(a.prefab);
            var animator = go.AddComponent<AgesGraphAnimator>();
            animator.graph = graph;
            animator.applyRootMotion = false;
            animator.manualUpdate = true;
            animator.enabled = false;
            animator.enabled = true;
            var labelObject = new GameObject("Label");
            labelObject.transform.SetParent(go.transform, false);
            labelObject.transform.localPosition = new Vector3(0f, 2.1f, 0f);
            var label = labelObject.AddComponent<TextMesh>();
            label.font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            labelObject.GetComponent<MeshRenderer>().sharedMaterial = label.font.material;
            label.anchor = TextAnchor.LowerCenter;
            label.alignment = TextAlignment.Center;
            label.characterSize = 0.045f;
            label.fontSize = 60;
            label.color = Color.white;
            return new Actor { go = go, animator = animator, label = label, radius = radius, angle = angle };
        }

        static void Place(Actor actor)
        {
            var at = new Vector3(Mathf.Sin(actor.angle) * actor.radius, 0f, Mathf.Cos(actor.angle) * actor.radius);
            // Moving with increasing angle goes clockwise seen from above; face along the motion.
            var forward = new Vector3(Mathf.Cos(actor.angle), 0f, -Mathf.Sin(actor.angle));
            actor.go.transform.SetPositionAndRotation(at, Quaternion.LookRotation(forward, Vector3.up));
        }

        static float TargetA(float t) => t < 3f ? 0f : t < 9f ? WalkSpeed : t < 16f ? RunSpeed : t < 22f ? WalkSpeed : 0f;
        static float TargetB(float t) => (RunSpeed * 0.5f) * (1f - Mathf.Cos(Mathf.PI * 2f * t / 14f));

        static string PhaseA(float speed) => speed < 0.5f ? "idle" : speed < 3f ? "walk" : "run";

        static void Step(Actor a, Actor b, float t, float dt, bool snap)
        {
            float ta = TargetA(t), tb = TargetB(t);
            a.speed = snap ? ta : Mathf.MoveTowards(a.speed, ta, 6f * dt);
            b.speed = tb;
            a.animator.SetFloat("speed", ta);
            b.animator.SetFloat("speed", tb);
            a.animator.Evaluate(dt);
            b.animator.Evaluate(dt);
            a.angle += a.speed / a.radius * dt;
            b.angle += b.speed / b.radius * dt;
            Place(a);
            Place(b);
            if (_camera != null)
                foreach (var actor in new[] { a, b }) actor.label.transform.rotation = _camera.transform.rotation;
            a.label.text = $"State machine\nspeed {ta:0.0} -> {PhaseA(ta)}";
            b.label.text = $"Blend space\nspeed {tb:0.0}";
        }

        static float Pelvis(Actor actor) => actor.go.transform.Find("Pelvis").localPosition.y;
        static Quaternion Thigh(Actor actor) => actor.go.transform.Find("Pelvis/ThighL").localRotation;

        // ---- validation -----------------------------------------------------------------------

        static void Validate(Assets a)
        {
            if (_failures > 0) return;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var actor = Spawn(a, a.machineGraph, 5f, 0f);
            var other = Spawn(a, a.spaceGraph, 3f, 2f);
            var bones = a.skeleton.Bind(actor.go.transform);
            Check("animgraph.bind_skeleton", bones.Skip(1).All(b => b != null), $"{bones.Count(b => b != null)} of {bones.Length} bones bound");

            // Idle holds still; walking swings the thigh; running swings it further.
            float Swing(float speed, float seconds)
            {
                float peak = 0f;
                for (float t = 0; t < seconds; t += 1f / 30f)
                {
                    actor.animator.SetFloat("speed", speed);
                    actor.animator.Evaluate(1f / 30f);
                    peak = Mathf.Max(peak, Quaternion.Angle(Quaternion.identity, Thigh(actor)));
                }
                return peak;
            }
            float idle = Swing(0f, 1.5f), walk = Swing(WalkSpeed, 2f), run = Swing(RunSpeed, 2f);
            Check("animgraph.state_machine_transitions", idle < 8f && walk > 15f && run > walk + 8f, $"thigh swing idle {idle:0.0}, walk {walk:0.0}, run {run:0.0} degrees");

            // The blend space interpolates between its clips.
            float SpaceSwing(float speed)
            {
                float peak = 0f;
                for (float t = 0; t < 2f; t += 1f / 30f)
                {
                    other.animator.SetFloat("speed", speed);
                    other.animator.Evaluate(1f / 30f);
                    peak = Mathf.Max(peak, Quaternion.Angle(Quaternion.identity, Thigh(other)));
                }
                return peak;
            }
            float s0 = SpaceSwing(0f), s1 = SpaceSwing(WalkSpeed), s2 = SpaceSwing(RunSpeed);
            Check("animgraph.blend_space", s0 < 8f && s1 > 15f && s2 > s1 + 8f, $"thigh swing {s0:0.0} / {s1:0.0} / {s2:0.0} degrees");

            // Same input twice gives the same pose (determinism).
            var first = Snapshot(actor);
            actor.animator.enabled = false; actor.animator.enabled = true;
            for (float t = 0; t < 2f; t += 1f / 30f) { actor.animator.SetFloat("speed", RunSpeed); actor.animator.Evaluate(1f / 30f); }
            var one = Snapshot(actor);
            actor.animator.enabled = false; actor.animator.enabled = true;
            for (float t = 0; t < 2f; t += 1f / 30f) { actor.animator.SetFloat("speed", RunSpeed); actor.animator.Evaluate(1f / 30f); }
            var two = Snapshot(actor);
            // A different input gives a different pose (a fresh instance that snaps to run at its first update can land
            // on the pose the long-running actor ended in, so the comparison is against walking, not against `first`).
            actor.animator.enabled = false; actor.animator.enabled = true;
            for (float t = 0; t < 2f; t += 1f / 30f) { actor.animator.SetFloat("speed", WalkSpeed); actor.animator.Evaluate(1f / 30f); }
            var three = Snapshot(actor);
            Check("animgraph.deterministic", one.SequenceEqual(two) && !one.SequenceEqual(three), "two fresh instances, same input, same pose; other input, other pose");

            // Cook is repeatable: same inputs give the same bytes.
            var before = a.machineGraph.Blob.ToArray();
            AgesGraphCooker.Cook(a.machineGraph);
            Check("animgraph.cook_repeatable", before.SequenceEqual(a.machineGraph.Blob), $"{before.Length} bytes");

            // A broken graph is rejected with a message, not a crash.
            var broken = ScriptableObject.CreateInstance<AgesAnimGraph>();
            broken.skeleton = a.skeleton;
            broken.nodes.Add(new AgesAnimGraph.Node { kind = AgesAnimGraph.NodeKind.Output, inputs = new[] { 5 } });
            bool rejected = !AgesGraphCooker.Cook(broken);
            Check("animgraph.rejects_bad_graph", rejected && !string.IsNullOrEmpty(broken.CookError), broken.CookError);
        }

        static float[] Snapshot(Actor actor) =>
            actor.go.GetComponentsInChildren<Transform>().Where(t => t != actor.go.transform)
                 .SelectMany(t => new[] { t.localPosition.x, t.localPosition.y, t.localPosition.z, t.localRotation.x, t.localRotation.y, t.localRotation.z, t.localRotation.w })
                 .ToArray();

        // ---- recording ------------------------------------------------------------------------

        static RenderTexture _target;
        static Texture2D _pixels;

        static void Render(Camera camera)
        {
            var request = new RenderPipeline.StandardRequest { destination = _target };
            RenderPipeline.SubmitRenderRequest(camera, request);
            RenderTexture.active = _target;
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
        }

        static UniversalRenderPipelineAsset Pipeline()
        {
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.rendererFeatures.Clear();
            EditorUtility.SetDirty(data);
            var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var s = new SerializedObject(asset);
            var list = s.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            s.FindProperty("m_DefaultRendererIndex").intValue = 0;
            s.ApplyModifiedPropertiesWithoutUndo();
            // High-quality shadows: 4096 map, 4 cascades fitted to the scene, soft shadows high.
            s.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            s.FindProperty("m_ShadowCascadeCount").intValue = 4;
            s.FindProperty("m_ShadowDistance").floatValue = 24f;
            s.FindProperty("m_SoftShadowsSupported").boolValue = true;
            s.FindProperty("m_SoftShadowQuality").intValue = (int)SoftShadowQuality.High;
            s.ApplyModifiedPropertiesWithoutUndo();
            EditorUtility.SetDirty(asset);
            AssetDatabase.SaveAssets();
            return asset;
        }

        static void Record(Assets a)
        {
            var asset = Pipeline();
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;

            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.42f, 0.46f, 0.52f);
            var floorMat = Lit("Floor", new Color(0.55f, 0.58f, 0.52f));
            var markMat = Lit("Mark", new Color(0.9f, 0.85f, 0.4f));
            var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
            floor.transform.position = new Vector3(0f, -0.25f, 0f);
            floor.transform.localScale = new Vector3(20f, 0.5f, 16f);
            floor.GetComponent<Renderer>().sharedMaterial = floorMat;
            // Posts on the two paths show how far each character has travelled.
            for (int i = 0; i < 24; i++)
            {
                float angle = i * Mathf.PI * 2f / 24f;
                foreach (float radius in new[] { 3f, 5f })
                {
                    var post = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
                    post.transform.position = new Vector3(Mathf.Sin(angle) * (radius + 0.9f), 0.2f, Mathf.Cos(angle) * (radius + 0.9f));
                    post.transform.localScale = new Vector3(0.1f, 0.2f, 0.1f);
                    post.GetComponent<Renderer>().sharedMaterial = markMat;
                }
            }

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.5f;
            sun.shadows = LightShadows.Soft;
            sun.shadowStrength = 1f;
            sun.transform.rotation = Quaternion.Euler(48f, -35f, 0f);

            var cameraObject = new GameObject("Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            camera.transform.position = new Vector3(0f, 7.5f, -9.5f);
            camera.transform.LookAt(new Vector3(0f, 0.8f, 0.3f));
            camera.fieldOfView = 40f;
            _camera = camera;
            camera.nearClipPlane = 0.3f;
            camera.farClipPlane = 60f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.55f, 0.7f, 0.85f);
            camera.allowHDR = true;
            var extra = camera.GetUniversalAdditionalCameraData();
            extra.renderPostProcessing = true;
            extra.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            extra.antialiasingQuality = AntialiasingQuality.High;
            extra.renderShadows = true;

            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AssetDatabase.CreateAsset(profile, Folder + "DemoVolume.asset");
            var tonemapping = profile.Add<Tonemapping>(true);
            tonemapping.mode.value = TonemappingMode.ACES;
            AssetDatabase.AddObjectToAsset(tonemapping, profile);
            var volume = new GameObject("Volume").AddComponent<Volume>();
            volume.sharedProfile = profile;

            var machine = Spawn(a, a.machineGraph, 5f, 0.4f);
            var space = Spawn(a, a.spaceGraph, 3f, 3.5f);
            foreach (var actor in new[] { machine, space })
                actor.label.transform.rotation = camera.transform.rotation;
            EditorSceneManager.SaveScene(scene, Folder + "AnimGraphDemo.unity");

            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/AnimGraphDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            float dt = 1f / Fps;
            Check("animgraph.gpu", true, $"{SystemInfo.graphicsDeviceName} {SystemInfo.graphicsDeviceType}");

            // Warm up (state machine starts in idle, the blend-space smoothing settles).
            for (int i = 0; i < 20; i++) { Step(machine, space, 0f, dt, true); }
            for (int i = 0; i < 4; i++) Render(camera);
            float[] stillTimes = { 1.5f, 6f, 12f, 16.5f, 19f, 25f };
            int still = 0;
            var motion = new List<float>();
            Vector3 lastA = machine.go.transform.position;
            for (int f = 0; f < Fps * Seconds; f++)
            {
                float t = f * dt;
                Step(machine, space, t, dt, false);
                motion.Add((machine.go.transform.position - lastA).magnitude / dt);
                lastA = machine.go.transform.position;
                Render(camera);
                File.WriteAllBytes($"{output}/video/frame_{f:D5}.png", _pixels.EncodeToPNG());
                if (still < stillTimes.Length && t >= stillTimes[still])
                {
                    File.WriteAllBytes($"{output}/stills/still_{still}_t{t:0.0}.png", _pixels.EncodeToPNG());
                    still++;
                }
            }
            Check("animgraph.video_frames", Directory.GetFiles(output + "/video").Length == Fps * Seconds && still == stillTimes.Length,
                  $"{Fps * Seconds} frames, {still} stills, top speed {motion.Max():0.0} m/s");
        }
    }
}
