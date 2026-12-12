// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Builds the five animation sample scenes and their assets from code.
using System;
using System.Collections.Generic;
using System.IO;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.Motion;
using Ages.Retarget;
using Ages.Retarget.EditorTools;
using UnityEditor;
using UnityEditor.Animations;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Samples.Animation
{
    public static class SampleBuilder
    {
        public const string Root = "Assets/AgesSamples/Animation";
        const string Content = Root + "/Content";
        public const string Scenes = Root + "/Scenes";

        public static readonly string[] SceneNames =
            { "Inertialization", "Retarget", "FullBodyIK", "MotionMatching", "Warping", "Crowd" };

        sealed class Character
        {
            public ProceduralRig rig;
            public GameObject prefab;
            public AgesSkeleton skeleton;
        }

        [MenuItem("Window/AGES/Animation/Build Sample Scenes")]
        public static void Build()
        {
            AssetDatabase.DeleteAsset(Content);
            AssetDatabase.DeleteAsset(Scenes);
            Directory.CreateDirectory(Content);
            Directory.CreateDirectory(Scenes);
            AssetDatabase.Refresh();

            var a = Persist(ProceduralRig.RigA(), "RigA");
            var b = Persist(ProceduralRig.RigB(), "RigB");
            var ground = Ground();

            var clips = new Dictionary<string, AgesClip>();
            var sources = new Dictionary<string, AnimationClip>();
            foreach (var spec in GaitGenerator.Library())
            {
                var source = Save(GaitGenerator.Generate(a.rig, spec), spec.name + ".anim");
                sources[spec.name] = source;
                clips[spec.name] = Clip(a, source, spec.name);
            }
            var vaultSource = Save(SampleContent.Vault(a.rig), "Vault.anim");
            var vault = Create<AgesClip>("Vault clip.asset");
            vault.skeleton = a.skeleton;
            vault.source = vaultSource;
            vault.rootMotionBone = a.rig.roles.root;
            vault.windows.Add(SampleContent.VaultWindow());
            Cook(vault);

            var rigA = Rig(a);
            var rigB = Rig(b);
            var retargeter = Create<AgesRetargeter>("A to B.asset");
            retargeter.sourceRig = rigA;
            retargeter.targetRig = rigB;
            AgesRigCooker.MapChainsByName(retargeter);
            retargeter.targetPoses.Add(SampleContent.TPose(b.rig));
            retargeter.AddDefaultOps();
            Cook(retargeter);

            var schema = Create<AgesMotionSchema>("Locomotion schema.asset");
            schema.skeleton = a.skeleton;
            schema.AddLocomotionChannels(a.rig.roles.left.foot, a.rig.roles.right.foot);
            Cook(schema);
            var database = Create<AgesMotionDatabase>("Locomotion database.asset");
            database.schema = schema;
            foreach (var spec in GaitGenerator.Library())
                database.entries.Add(new AgesMotionEntry { clip = clips[spec.name], loop = spec.loop });
            Cook(database);

            // Mecanim characters that stay on the spot play clips without travel.
            AnimationClip InPlace(string name, float speed)
            {
                var spec = GaitSpec.Loop(name, speed);
                spec.inPlace = true;
                return Save(GaitGenerator.Generate(a.rig, spec), name + " in place.anim");
            }
            var controller = Controller(("Idle", InPlace("Idle", 0)), ("Walk", InPlace("Walk", GaitGenerator.Walk)),
                ("Run", InPlace("Run", GaitGenerator.Run)));
            AssetDatabase.SaveAssets();

            InertializationScene(a, controller, ground);
            RetargetScene(a, b, retargeter, new[] { clips["Walk"], clips["Jog"], clips["Run"] }, ground);
            IKScene(a, rigA, clips["Idle"], ground);
            MotionMatchingScene(a, database, ground);
            WarpingScene(a, vault, clips["Walk"], ground);
            CrowdScene(a, new[] { clips["Walk"], clips["Jog"], clips["Run"], clips["Idle"] }, ground);

            // The generated rigs were only templates for the prefabs.
            Object.DestroyImmediate(a.rig.gameObject);
            Object.DestroyImmediate(b.rig.gameObject);
            AssetDatabase.SaveAssets();
            Debug.Log("AGES-INFO animation sample scenes built in " + Scenes);
        }

        // ---- assets -------------------------------------------------------------------------

        static T Create<T>(string file) where T : ScriptableObject
        {
            var asset = ScriptableObject.CreateInstance<T>();
            AssetDatabase.CreateAsset(asset, Content + "/" + file);
            return asset;
        }

        static T Save<T>(T o, string file) where T : Object
        {
            AssetDatabase.CreateAsset(o, Content + "/" + file);
            return o;
        }

        static void Cook(AgesCookedAsset asset)
        {
            EditorUtility.SetDirty(asset);
            if (!AgesCooker.Cook(asset)) throw new InvalidOperationException(asset.name + ": " + asset.CookError);
        }

        static Character Persist(ProceduralRig rig, string name)
        {
            var renderer = rig.gameObject.GetComponentInChildren<SkinnedMeshRenderer>();
            Save(rig.mesh, name + " body.asset");
            Save(rig.avatar, name + " avatar.asset");
            Save(renderer.sharedMaterial, name + ".mat");
            var prefab = PrefabUtility.SaveAsPrefabAsset(rig.gameObject, Content + "/" + name + ".prefab");
            var skeleton = Create<AgesSkeleton>(name + " skeleton.asset");
            skeleton.source = prefab;
            skeleton.avatar = rig.avatar;
            Cook(skeleton);
            return new Character { rig = rig, prefab = prefab, skeleton = skeleton };
        }

        static AgesClip Clip(Character c, AnimationClip source, string name)
        {
            var clip = Create<AgesClip>(name + " clip.asset");
            clip.skeleton = c.skeleton;
            clip.source = source;
            clip.rootMotionBone = c.rig.roles.root;
            Cook(clip);
            return clip;
        }

        static AgesRig Rig(Character c)
        {
            var rig = Create<AgesRig>(c.prefab.name + " rig.asset");
            SampleContent.FillRig(rig, c.rig, c.skeleton);
            Cook(rig);
            return rig;
        }

        static AnimatorController Controller(params (string name, AnimationClip clip)[] states)
        {
            var controller = AnimatorController.CreateAnimatorControllerAtPath(Content + "/Locomotion.controller");
            var machine = controller.layers[0].stateMachine;
            foreach (var (name, clip) in states)
            {
                controller.AddParameter(name, AnimatorControllerParameterType.Trigger);
                var state = machine.AddState(name);
                state.motion = clip;
                var any = machine.AddAnyStateTransition(state);
                any.hasExitTime = false;
                any.duration = 0f;
                any.canTransitionToSelf = false;
                any.AddCondition(AnimatorConditionMode.If, 0, name);
            }
            return controller;
        }

        static Material Material(string name, Color colour, Texture texture = null)
        {
            var shader = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline != null
                ? UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline.defaultShader
                : Shader.Find("Standard");
            var material = new UnityEngine.Material(shader) { color = colour };
            if (texture != null)
            {
                material.mainTexture = texture;
                material.mainTextureScale = new Vector2(30, 30);
            }
            return Save(material, name + ".mat");
        }

        static Material Ground()
        {
            // Half metre squares, so a sliding foot shows.
            var texture = new Texture2D(2, 2) { filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Repeat };
            var dark = new Color(0.30f, 0.32f, 0.34f);
            var light = new Color(0.42f, 0.44f, 0.46f);
            texture.SetPixels(new[] { dark, light, light, dark });
            texture.Apply();
            Save(texture, "Checker.asset");
            return Material("Ground", Color.white, texture);
        }

        // ---- scenes -------------------------------------------------------------------------

        static T Scene<T>(Material ground, Vector3 cameraAt, Vector3 lookAt) where T : SampleDirector
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var light = new GameObject("Sun").AddComponent<Light>();
            light.type = LightType.Directional;
            light.intensity = 1.2f;
            light.shadows = LightShadows.Soft;
            light.transform.rotation = Quaternion.Euler(48f, 205f, 0);
            RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.45f, 0.47f, 0.52f);

            var floor = GameObject.CreatePrimitive(PrimitiveType.Plane);
            floor.name = "Ground";
            floor.transform.localScale = new Vector3(6, 1, 6);
            floor.GetComponent<Renderer>().sharedMaterial = ground;

            var camera = new GameObject("Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            camera.fieldOfView = 40f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.16f, 0.18f, 0.22f);
            camera.transform.position = cameraAt;
            camera.transform.rotation = Quaternion.LookRotation(lookAt - cameraAt);

            var director = new GameObject("Director").AddComponent<T>();
            director.view = camera;
            return director;
        }

        static void SaveScene(string name) =>
            EditorSceneManager.SaveScene(EditorSceneManager.GetActiveScene(), Scenes + "/" + name + ".unity");

        static GameObject Spawn(Character c, string name, Vector3 at)
        {
            var go = (GameObject)PrefabUtility.InstantiatePrefab(c.prefab);
            go.name = name;
            go.transform.position = at;
            return go;
        }

        /// <summary>Text readable by a camera looking down -Z.</summary>
        static TextMesh Label(string text, Vector3 at, float size = 0.045f)
        {
            var mesh = new GameObject("Label").AddComponent<TextMesh>();
            var font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            mesh.font = font;
            mesh.GetComponent<MeshRenderer>().sharedMaterial = font.material;
            mesh.text = text;
            mesh.fontSize = 64;
            mesh.characterSize = size * 0.5f;
            mesh.anchor = TextAnchor.MiddleCenter;
            mesh.transform.position = at;
            mesh.transform.rotation = Quaternion.Euler(0, 180f, 0);
            return mesh;
        }

        static Transform Marker(PrimitiveType shape, string name, Vector3 at, Vector3 scale, Material material)
        {
            var go = GameObject.CreatePrimitive(shape);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.position = at;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go.transform;
        }

        static AgesAnimator Native(GameObject go, AgesSkeleton skeleton, AgesRootMotionTarget rootMotion)
        {
            var animator = go.AddComponent<AgesAnimator>();
            animator.skeleton = skeleton;
            animator.rootMotion = rootMotion;
            return animator;
        }

        static void InertializationScene(Character a, AnimatorController controller, Material ground)
        {
            var director = Scene<InertializationDemo>(ground, new Vector3(0, 1.5f, 5.2f), new Vector3(0, 0.95f, 0));
            director.seconds = 12f;
            Animator Mecanim(string name, float x)
            {
                var go = Spawn(a, name, new Vector3(x, 0, 0));
                go.transform.rotation = Quaternion.Euler(0, 35f, 0);
                var animator = go.GetComponent<Animator>();
                animator.runtimeAnimatorController = controller;
                animator.applyRootMotion = false;
                animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;
                return animator;
            }
            // The camera looks down -Z, so +X is on the left of the picture.
            director.plain = Mecanim("Plain", 1.1f);
            director.smoothed = Mecanim("Inertialized", -1.1f);
            director.inertialization = director.smoothed.gameObject.AddComponent<AgesInertialization>();
            director.inertialization.skeleton = a.skeleton;
            Label("Zero-length transition", new Vector3(1.1f, 2.15f, 0));
            Label("+ AGES inertialization", new Vector3(-1.1f, 2.15f, 0));
            SaveScene("Inertialization");
        }

        static void RetargetScene(Character a, Character b, AgesRetargeter retargeter, AgesClip[] clips, Material ground)
        {
            var eye = new Vector3(2.6f, 1.9f, 5.4f);
            var director = Scene<RetargetDemo>(ground, eye, new Vector3(0, 1.05f, 0));
            director.seconds = 15f;
            director.source = Native(Spawn(a, "Source", new Vector3(0.9f, 0, 0)), a.skeleton, AgesRootMotionTarget.None);
            var go = Spawn(b, "Target", new Vector3(-0.9f, 0, 0));
            var target = go.AddComponent<AgesRetargetRuntime>();
            target.skeleton = b.skeleton;
            target.retargeter = retargeter;
            target.source = director.source;
            director.target = target;
            director.clips = clips;
            // Two short lines over each character, turned to the (oblique) camera so they do not run together.
            foreach (var (text, at) in new[]
                     {
                         ("Source\n34 bones, T-pose", new Vector3(0.9f, 2.45f, 0)),
                         ("Retargeted\n52 bones, A-pose, 1.3x", new Vector3(-0.9f, 2.45f, 0)),
                     })
            {
                var label = Label(text, at, 0.032f);
                var away = at - eye;
                label.transform.rotation = Quaternion.LookRotation(new Vector3(away.x, 0, away.z));
            }
            SaveScene("Retarget");
        }

        static void IKScene(Character a, AgesRig rig, AgesClip idle, Material ground)
        {
            var director = Scene<FullBodyIKDemo>(ground, new Vector3(2.2f, 1.5f, 3.6f), new Vector3(0, 0.95f, 0));
            director.seconds = 15f;
            var go = Spawn(a, "Character", Vector3.zero);
            director.character = Native(go, a.skeleton, AgesRootMotionTarget.None);
            director.ik = go.AddComponent<AgesIK>();
            director.ik.rig = rig;
            director.idle = idle;
            var material = Material("Goal", new Color(1f, 0.35f, 0.2f));
            director.goals = new[] { "LeftHand", "RightHand", "LeftFoot", "RightFoot" };
            director.centres = new[]
            {
                new Vector3(-0.45f, 1.2f, 0.3f), new Vector3(0.45f, 1.2f, 0.3f),
                new Vector3(-0.15f, 0.2f, 0.05f), new Vector3(0.15f, 0.2f, 0.05f),
            };
            director.reach = new[]
            {
                new Vector3(0.18f, 0.3f, 0.18f), new Vector3(0.18f, 0.3f, 0.18f),
                new Vector3(0.05f, 0.12f, 0.25f), new Vector3(0.05f, 0.12f, 0.25f),
            };
            director.markers = new Transform[4];
            for (int i = 0; i < 4; i++)
                director.markers[i] = Marker(PrimitiveType.Sphere, director.goals[i], director.centres[i], Vector3.one * 0.07f, material);
            Label("Full body IK: hands and feet follow the markers", new Vector3(0, 2.15f, 0), 0.035f);
            SaveScene("FullBodyIK");
        }

        static void MotionMatchingScene(Character a, AgesMotionDatabase database, Material ground)
        {
            var director = Scene<MotionMatchingDemo>(ground, new Vector3(4.5f, 3.2f, 4.5f), new Vector3(0, 0.8f, 0));
            director.seconds = 18f;
            var matcher = Spawn(a, "Character", Vector3.zero).AddComponent<AgesMotionMatcher>();
            matcher.skeleton = a.skeleton;
            matcher.databases.Add(database);
            matcher.playRateMin = 0.85f;
            matcher.playRateMax = 1.15f;
            director.character = matcher;
            var material = Material("Trajectory", new Color(0.3f, 0.9f, 0.5f));
            director.dots = new Transform[12];
            for (int i = 0; i < director.dots.Length; i++)
                director.dots[i] = Marker(PrimitiveType.Sphere, "Dot", new Vector3(0, -10, 0), Vector3.one * 0.08f, material);
            SaveScene("MotionMatching");
        }

        static void WarpingScene(Character a, AgesClip vault, AgesClip walk, Material ground)
        {
            var director = Scene<WarpingDemo>(ground, new Vector3(4.5f, 2.6f, 5f), new Vector3(0, 0.6f, 1.4f));
            director.seconds = 18f;
            director.vault = vault;
            director.walk = walk;
            director.plain = Native(Spawn(a, "Unwarped", new Vector3(1.2f, 0, 0)), a.skeleton, AgesRootMotionTarget.Transform);
            var go = Spawn(a, "Warped", new Vector3(-1.2f, 0, 0));
            director.warped = Native(go, a.skeleton, AgesRootMotionTarget.Transform);
            director.warping = go.AddComponent<AgesMotionWarping>();
            var pose = go.AddComponent<AgesPoseWarping>();
            var roles = a.rig.roles;
            pose.rootBone = roles.root;
            pose.pelvisBone = roles.hips;
            pose.spineBones = new List<string>(roles.spine);
            // No IK foot bones: the rig has none, and warping moves them away from the legs unless
            // something solves the legs to them afterwards. So no stride warping either.
            pose.stride = false;
            pose.mode = AgesPoseWarpMode.Manual;
            director.poseWarping = pose;

            var box = Material("Box", new Color(0.55f, 0.45f, 0.3f));
            var mark = Material("Landing", new Color(0.3f, 0.9f, 0.5f));
            director.boxes = new Transform[2];
            director.markers = new Transform[2];
            for (int i = 0; i < 2; i++)
            {
                director.boxes[i] = Marker(PrimitiveType.Cube, "Box", Vector3.zero, new Vector3(1f, 0.4f, 0.3f), box);
                director.markers[i] = Marker(PrimitiveType.Cube, "Landing", Vector3.zero, new Vector3(0.12f, 0.02f, 0.5f), mark);
            }
            director.title = Label("Motion warping", new Vector3(0, 2.2f, 0), 0.035f);
            director.title.transform.rotation = Quaternion.Euler(0, 222f, 0);
            Label("without", new Vector3(1.2f, 1.9f, 0), 0.04f);
            Label("with AGES warping", new Vector3(-1.2f, 1.9f, 0), 0.04f);
            SaveScene("Warping");
        }

        static void CrowdScene(Character a, AgesClip[] clips, Material ground)
        {
            var director = Scene<CrowdDemo>(ground, new Vector3(0, 4, 8), new Vector3(0, 0.5f, -7));
            director.seconds = 12f;
            var template = (GameObject)Object.Instantiate(a.prefab);
            template.name = "CrowdMember";
            Native(template, a.skeleton, AgesRootMotionTarget.None);
            var prefab = PrefabUtility.SaveAsPrefabAsset(template, Content + "/CrowdMember.prefab");
            Object.DestroyImmediate(template);
            director.prefab = prefab.GetComponent<AgesAnimator>();
            director.clips = clips;
            SaveScene("Crowd");
        }
    }
}
