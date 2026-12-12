// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Move;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Samples.Movement.EditorTools
{
    /// <summary>Builds MotionPlayground.unity (DESIGN §11) from code.</summary>
    public static class PlaygroundBuilder
    {
        public const string Folder = "Assets/AgesSamples/Movement";
        public const string ScenePath = Folder + "/MotionPlayground.unity";
        public const string NetScenePath = Folder + "/MotionNet.unity";

        static Material s_Ground, s_Block, s_Platform, s_Pad, s_Portal, s_Player, s_Walker, s_Ghost, s_Nose;
        static AgesMovementSet s_Set;
        static AgesMotionWorld s_World;
        static PlaygroundDirector s_Director;

        [MenuItem("Tools/AGES/Movement/Build Motion Playground")]
        public static void Build()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            Materials();
            s_Set = SetAsset();
            s_World = new GameObject("Motion World").AddComponent<AgesMotionWorld>();
            s_Director = new GameObject("Playground").AddComponent<PlaygroundDirector>();
            s_Director.world = s_World;
            var camera = Camera.main;
            camera.transform.position = new Vector3(0, 18, -28);
            camera.transform.LookAt(new Vector3(0, 0, -2));
            s_Director.view = camera;

            Box("Ground", new Vector3(0, -0.5f, 0), new Vector3(60, 1, 50), s_Ground);
            Player();
            Ramps();
            Stairs();
            Ledge();
            Corner();
            Tunnel();
            Platforms();
            Pads();
            Ghost();

            EditorSceneManager.SaveScene(scene, ScenePath);
            AssetDatabase.SaveAssets();
            Debug.Log($"AGES-PASS move.sample built {ScenePath} with {Object.FindObjectsByType<AgesCharacterMotor>().Length} characters");
        }

        /// <summary>The Net mode scene: one server and two clients on a flat course.</summary>
        [MenuItem("Tools/AGES/Movement/Build Motion Net Scene")]
        public static void BuildNet()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            Materials();
            s_Set = SetAsset();
            var camera = Camera.main;
            camera.transform.position = new Vector3(0, 11, -14);
            camera.transform.LookAt(new Vector3(0, 0, 0));
            Box("Ground", new Vector3(0, -0.5f, 0), new Vector3(40, 1, 30), s_Ground);
            Box("Step", new Vector3(-3, 0.1f, 3), new Vector3(6, 0.2f, 2), s_Block);
            var net = new GameObject("Net").AddComponent<PlaygroundNet>();
            string[] names = { "Server", "Client 1", "Client 2" };
            for (int p = 0; p < 3; p++)
            {
                s_World = new GameObject(names[p] + " world").AddComponent<AgesMotionWorld>();
                s_World.automatic = false;
                s_World.networked = true;
                net.peers[p] = new PlaygroundNet.Peer { world = s_World };
                for (int c = 0; c < 2; c++)
                {
                    // Their paths never cross: bumping into a delayed copy mispredicts by itself.
                    var motor = Character($"{names[p]} character {c + 1}", new Vector3(c * 9f - 5f, 0, 0), c == 0 ? s_Player : s_Walker);
                    net.peers[p].characters.Add(motor);
                    // Only client 1's view is drawn.
                    if (p != 1)
                        foreach (var renderer in motor.visual.GetComponentsInChildren<Renderer>()) renderer.enabled = false;
                }
            }
            for (int c = 0; c < 2; c++)
            {
                var ghost = new GameObject($"Server ghost {c + 1}").transform;
                Visual(ghost, s_Ghost);
                ghost.position = new Vector3(c * 9f - 5f, 0.9f, 1.2f);
                net.serverGhosts.Add(ghost);
            }
            EditorSceneManager.SaveScene(scene, NetScenePath);
            AssetDatabase.SaveAssets();
            Debug.Log($"AGES-PASS move.sample built {NetScenePath}");
        }

        public static void BuildAll()
        {
            Build();
            BuildNet();
        }

        // ------------------------------------------------------------- course

        static void Player()
        {
            var player = Character("Player", new Vector3(0, 0, -1), s_Player);
            s_Director.playable.Add(player);
            var jumper = Character("Double Jumper", new Vector3(3, 0, -1), s_Player);
            var route = Route(jumper, 0, new[] { Go(3, 1, jump: true, wait: 1.5f), Go(7, 1, jump: true, wait: 1.5f) });
            route.doubleJump = true;
            s_Director.playable.Add(jumper);
            var dasher = Character("Dasher", new Vector3(-8, 0, -1.5f), s_Walker);
            Route(dasher, 40, new[] { Go(-7, -1.5f, dash: true, wait: 0.6f), Go(-2, -1.5f, wait: 0.8f), Go(-8, -1.5f, wait: 0.5f) });
        }

        static void Ramps()
        {
            float[] angles = { 30, 44, 50 };
            for (int i = 0; i < 3; i++)
            {
                float x = -16 + 3 * i, a = angles[i] * Mathf.Deg2Rad, length = 5f;
                var along = new Vector3(0, Mathf.Sin(a), Mathf.Cos(a));
                var normal = new Vector3(0, Mathf.Cos(a), -Mathf.Sin(a));
                var foot = new Vector3(x, 0, 4);
                Box($"Ramp {angles[i]}°", foot + along * (length * 0.5f) - normal * 0.25f, new Vector3(2.4f, 0.5f, length), s_Block,
                    Quaternion.Euler(-angles[i], 0, 0));
                Vector3 top = foot + along * length;
                Box($"Ramp {angles[i]}° top", new Vector3(x, top.y * 0.5f, top.z + 1.25f), new Vector3(2.4f, top.y, 2.5f), s_Block);
                var walker = Character($"Ramp {angles[i]}° walker", new Vector3(x, 0, 1.5f), s_Walker);
                Route(walker, 25 * i, new[] { Go(x, top.z + 1.2f, wait: 0.8f), Go(x, 1.5f, wait: 0.8f) });
            }
        }

        static void Stairs()
        {
            float[] rises = { 0.2f, 0.35f, 0.45f };
            for (int i = 0; i < 3; i++)
            {
                float x = -5 + 3 * i, rise = rises[i];
                for (int s = 0; s < 6; s++)
                {
                    float run = s == 5 ? 2.5f : 0.4f, height = (s + 1) * rise;
                    Box($"Stairs {rise} #{s}", new Vector3(x, height * 0.5f, 4 + s * 0.4f + run * 0.5f), new Vector3(2.4f, height, run), s_Block);
                }
                var walker = Character($"Stair {rise} walker", new Vector3(x, 0, 1.5f), s_Walker);
                Route(walker, 25 * i, new[] { Go(x, 7.5f, wait: 0.8f), Go(x, 1.5f, wait: 0.8f) });
            }
        }

        // A raised ledge to walk along and perch on, reached by low steps.
        static void Ledge()
        {
            for (int s = 0; s < 4; s++)
                Box($"Ledge step #{s}", new Vector3(5.5f, (s + 1) * 0.125f, 4 + s * 0.4f + 0.2f), new Vector3(2, (s + 1) * 0.25f, 0.4f), s_Block);
            Box("Ledge", new Vector3(6, 0.5f, 7.1f), new Vector3(3, 1, 3), s_Block);
            var walker = Character("Ledge walker", new Vector3(5.5f, 0, 2), s_Walker);
            Route(walker, 60, new[] { Go(5.5f, 6.5f), Go(7.35f, 6.5f, speed: 1.2f, wait: 1f), Go(7.35f, 8.4f, speed: 1.2f, wait: 1f),
                Go(5.5f, 7), Go(5.5f, 2, wait: 1f) });
        }

        static void Corner()
        {
            Box("Corner wall A", new Vector3(13, 1, 8), new Vector3(0.4f, 2, 6), s_Block);
            Box("Corner wall B", new Vector3(11, 1, 11), new Vector3(4.4f, 2, 0.4f), s_Block);
            var walker = Character("Corner walker", new Vector3(10, 0, 4), s_Walker);
            Route(walker, 0, new[] { Go(15, 13), Go(10, 4, wait: 0.5f) });
        }

        static void Tunnel()
        {
            Box("Tunnel roof", new Vector3(-4, 1.8f, -5), new Vector3(4, 1, 2.4f), s_Block);
            Box("Tunnel back wall", new Vector3(-4, 1.15f, -3.65f), new Vector3(4, 2.3f, 0.3f), s_Block);
            // The near wall is low so the camera sees inside.
            Box("Tunnel front kerb", new Vector3(-4, 0.2f, -6.35f), new Vector3(4, 0.4f, 0.3f), s_Block);
            var sneak = Character("Sneak", new Vector3(-8, 0, -5), s_Walker);
            Route(sneak, 0, new[] { Go(-6.8f, -5, crouch: true), Go(-1.2f, -5, crouch: true), Go(0, -5, wait: 0.8f),
                Go(-1.2f, -5, crouch: true), Go(-6.8f, -5, crouch: true), Go(-8, -5, wait: 0.8f) });
        }

        static void Platforms()
        {
            Mover("Elevator", PrimitiveType.Cube, new Vector3(14, 0.15f, -4), new Vector3(3, 0.3f, 3), PlaygroundMover.Path.Elevator, 3f, 6f);
            Mover("Shuttle", PrimitiveType.Cube, new Vector3(0, 0.3f, -13), new Vector3(4, 0.4f, 3), PlaygroundMover.Path.Shuttle, 6f, 8f);
            Mover("Disc", PrimitiveType.Cylinder, new Vector3(-12, 0.2f, -12), new Vector3(6, 0.2f, 6), PlaygroundMover.Path.Disc, 0f, 10f);
            Character("Elevator rider", new Vector3(14, 0.35f, -4), s_Walker);
            Character("Shuttle rider", new Vector3(0, 0.55f, -13), s_Walker);
            Character("Disc rider", new Vector3(-10.2f, 0.45f, -12), s_Walker);
        }

        static void Pads()
        {
            var jump = Pad("Jump pad", new Vector3(4, 0.02f, -5), s_Pad);
            jump.launchVelocity = new Vector3(5, 9, 0);
            var hopper = Character("Hopper", new Vector3(1, 0, -5), s_Walker);
            Route(hopper, 0, new[] { Go(4, -5, wait: 1.6f), Go(9, -7), Go(1, -7), Go(1, -5, wait: 0.5f) });

            var portal = Pad("Teleporter", new Vector3(8, 0.02f, -2.5f), s_Portal);
            portal.kind = PlaygroundPad.Kind.Teleport;
            var exit = new GameObject("Teleport exit").transform;
            exit.position = new Vector3(11, 0.02f, -8);
            portal.destination = exit;
            Disc("Exit marker", exit.position, s_Portal);
            var traveller = Character("Traveller", new Vector3(5, 0, -2.5f), s_Walker);
            Route(traveller, 30, new[] { Go(8, -2.5f, wait: 0.8f), Go(11, -10, wait: 0.2f), Go(5, -10), Go(5, -2.5f, wait: 0.5f) });
        }

        static void Ghost()
        {
            var jumper = Character("Hot swap jumper", new Vector3(16, 0, 5), s_Player);
            var ghost = new GameObject("Ghost").transform;
            Visual(ghost, s_Ghost);
            ghost.position = new Vector3(16, 0.9f, 6.2f);
            var compare = s_Director.gameObject.AddComponent<PlaygroundGhost>();
            compare.jumper = jumper;
            compare.ghost = ghost;
            s_Director.ghost = compare;
        }

        // ------------------------------------------------------------- pieces

        static PlaygroundRoute.Point Go(float x, float z, float speed = 3f, bool crouch = false, bool jump = false, bool dash = false,
            float wait = 0f) => new PlaygroundRoute.Point
        {
            position = new Vector3(x, 0, z), speed = speed, crouch = crouch, jump = jump, dash = dash, wait = wait,
        };

        static PlaygroundRoute Route(AgesCharacterMotor motor, int delayTicks, IEnumerable<PlaygroundRoute.Point> points)
        {
            var route = motor.gameObject.AddComponent<PlaygroundRoute>();
            route.delayTicks = delayTicks;
            route.points.AddRange(points);
            s_Director.routes.Add(route);
            return route;
        }

        static AgesCharacterMotor Character(string name, Vector3 feet, Material material)
        {
            var go = new GameObject(name, typeof(CapsuleCollider), typeof(Rigidbody));
            go.transform.position = feet + Vector3.up * 0.02f;
            go.GetComponent<Rigidbody>().isKinematic = true;
            var capsule = go.GetComponent<CapsuleCollider>();
            capsule.radius = 0.35f;
            capsule.height = 1.8f;
            capsule.center = new Vector3(0, 0.9f, 0);
            var visual = new GameObject("Visual").transform;
            visual.SetParent(go.transform, false);
            visual.localPosition = capsule.center;
            Visual(visual, material);
            var motor = go.AddComponent<AgesCharacterMotor>();
            motor.movementSet = s_Set;
            motor.world = s_World;
            motor.visual = visual;
            return motor;
        }

        // A capsule with a visor, so facing shows. Centred on the parent.
        static void Visual(Transform parent, Material material)
        {
            var body = Primitive("Body", PrimitiveType.Capsule, material);
            body.transform.SetParent(parent, false);
            body.transform.localScale = new Vector3(0.7f, 0.9f, 0.7f);
            var visor = Primitive("Visor", PrimitiveType.Cube, s_Nose);
            visor.transform.SetParent(parent, false);
            visor.transform.localPosition = new Vector3(0, 0.45f, 0.3f);
            visor.transform.localScale = new Vector3(0.42f, 0.16f, 0.16f);
        }

        static GameObject Primitive(string name, PrimitiveType type, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go;
        }

        static GameObject Box(string name, Vector3 center, Vector3 size, Material material, Quaternion? rotation = null)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.SetPositionAndRotation(center, rotation ?? Quaternion.identity);
            go.transform.localScale = size;
            go.GetComponent<Renderer>().sharedMaterial = material;
            go.isStatic = true;
            return go;
        }

        static void Mover(string name, PrimitiveType shape, Vector3 position, Vector3 size, PlaygroundMover.Path path, float amplitude,
            float period)
        {
            var root = new GameObject(name);
            root.transform.position = position;
            root.transform.localScale = size;
            var visual = Primitive("Visual", shape, s_Platform);
            visual.transform.SetParent(root.transform, false);
            if (shape == PrimitiveType.Cube) root.AddComponent<BoxCollider>();
            else
            {
                var mesh = root.AddComponent<MeshCollider>();
                mesh.sharedMesh = visual.GetComponent<MeshFilter>().sharedMesh;
                mesh.convex = true;
                // Spokes make the turning visible.
                for (int i = 0; i < 2; i++)
                {
                    var spoke = Primitive("Spoke", PrimitiveType.Cube, s_Pad);
                    spoke.transform.SetParent(visual.transform, false);
                    spoke.transform.localPosition = new Vector3(0, 1f, 0);
                    spoke.transform.localRotation = Quaternion.Euler(0, 90 * i, 0);
                    spoke.transform.localScale = new Vector3(0.06f, 0.1f, 0.95f);
                }
            }
            root.AddComponent<AgesMotionBody>();
            var mover = root.AddComponent<PlaygroundMover>();
            mover.path = path;
            mover.amplitude = amplitude;
            mover.period = period;
            mover.visual = visual.transform;
            mover.SetRest();
            s_Director.movers.Add(mover);
        }

        static void Disc(string name, Vector3 position, Material material)
        {
            var disc = Primitive(name, PrimitiveType.Cylinder, material);
            disc.transform.position = position;
            disc.transform.localScale = new Vector3(1.6f, 0.01f, 1.6f);
        }

        static PlaygroundPad Pad(string name, Vector3 position, Material material)
        {
            Disc(name + " disc", position, material);
            var pad = new GameObject(name).AddComponent<PlaygroundPad>();
            pad.transform.position = position;
            s_Director.pads.Add(pad);
            return pad;
        }

        // ------------------------------------------------------------- assets

        static void Materials()
        {
            if (!AssetDatabase.IsValidFolder(Folder + "/Materials")) AssetDatabase.CreateFolder(Folder, "Materials");
            s_Ground = Material("Ground", new Color(0.32f, 0.34f, 0.37f));
            s_Block = Material("Block", new Color(0.62f, 0.64f, 0.68f));
            s_Platform = Material("Platform", new Color(0.85f, 0.55f, 0.2f));
            s_Pad = Material("Pad", new Color(0.95f, 0.8f, 0.15f));
            s_Portal = Material("Portal", new Color(0.55f, 0.35f, 0.85f));
            s_Player = Material("Player", new Color(0.15f, 0.7f, 0.55f));
            s_Walker = Material("Walker", new Color(0.2f, 0.45f, 0.85f));
            s_Ghost = Material("Ghost", new Color(0.92f, 0.94f, 0.98f));
            s_Nose = Material("Visor", new Color(0.08f, 0.08f, 0.1f));
        }

        static Material Material(string name, Color color)
        {
            string path = $"{Folder}/Materials/{name}.mat";
            var material = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (material == null)
            {
                material = new Material(Shader.Find("Universal Render Pipeline/Lit"));
                AssetDatabase.CreateAsset(material, path);
            }
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", 0.2f);
            EditorUtility.SetDirty(material);
            return material;
        }

        static AgesMovementSet SetAsset()
        {
            string path = Folder + "/PlaygroundSet.asset";
            var set = AssetDatabase.LoadAssetAtPath<AgesMovementSet>(path);
            if (set != null) return set;
            set = ScriptableObject.CreateInstance<AgesMovementSet>();
            set.common.perchRadiusThreshold = 0.15f;
            AssetDatabase.CreateAsset(set, path);
            return set;
        }
    }
}
