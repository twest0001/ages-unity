// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;

namespace Ages.Physics.Demo
{
    public enum AgesDemoScenario { Stacking, Pile, Joints, Queries, Coexistence, HotSwap }

    /// <summary>
    /// Builds one of the sample scenes from code: put it on an object with an
    /// AgesPhysicsWorld and press Play. Tick() drives anything scripted.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Physics/Samples/Physics Demo")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/World.png")]
    public sealed class AgesPhysicsDemo : MonoBehaviour
    {
        [Tooltip("Which demo scene to build when the component starts.")]
        public AgesDemoScenario scenario;
        [Range(10, 2000)] public int bodyCount = 1000;
        [Tooltip("Stacking: when the first ball is thrown, at the pyramid; one for the tower follows 3 s later (0 = never).")]
        public float ballAt = 4f;
        [Tooltip("Coexistence: the PhysX paddle sweeps back and forth.")] public bool movePaddle = true;
        [Tooltip("Hot-swap: when the native library is swapped (0 = never). Editor only.")] public float swapAt = 4f;

        public static readonly Color Amber = new Color(0.95f, 0.62f, 0.18f);
        public static readonly Color AmberDark = new Color(0.72f, 0.38f, 0.1f);
        public static readonly Color Sand = new Color(0.93f, 0.82f, 0.55f);
        public static readonly Color Static = new Color(0.42f, 0.44f, 0.48f);
        public static readonly Color PhysXGreen = new Color(0.35f, 0.72f, 0.45f);
        public static readonly Color Cyan = new Color(0.25f, 0.8f, 0.95f);

        public bool Built { get; private set; }
        public float Time { get; private set; }
        public AgesPhysicsWorld World { get; private set; }
        public readonly List<AgesBody> Bodies = new List<AgesBody>();
        public readonly List<AgesJoint> Joints = new List<AgesJoint>();
        public AgesPhysXMirror Mirror { get; private set; }
        public TerrainData Terrain { get; private set; }
        /// <summary>Joint demo: chain links from the anchor down.</summary>
        public readonly List<AgesBody> Chain = new List<AgesBody>();
        [Tooltip("Joints the joint demo builds, one for each kind of joint.")]
        public AgesJoint LimitHinge, MotorHinge, Slider, Cone, Breakable;
        public string SwapText { get; private set; }
        public int RayHits { get; private set; }

        readonly Dictionary<Color, Material> _materials = new Dictionary<Color, Material>();
        readonly List<Object> _owned = new List<Object>();
        readonly System.Random _random = new System.Random(1234);
        Transform _root;
        Rigidbody _paddle;
        bool _thrown, _swapped;
        int _balls;
        float _sliderFlip;
        Mesh _rays;
        Vector3[] _rayPoints;
        Color[] _rayColours;
        Transform _probe;

        void Start()
        {
            if (!Built) Build();
        }

        void FixedUpdate() => Tick(UnityEngine.Time.fixedDeltaTime);

        /// <summary>Creates the scenario's objects under this one.</summary>
        public void Build()
        {
            if (Built) return;
            Built = true;
            World = GetComponent<AgesPhysicsWorld>();
            if (World == null) World = gameObject.AddComponent<AgesPhysicsWorld>();
            _root = new GameObject(scenario + " scene").transform;
            _root.SetParent(transform, false);
            switch (scenario)
            {
                case AgesDemoScenario.Stacking: BuildStacking(); break;
                case AgesDemoScenario.Pile: BuildPile(); break;
                case AgesDemoScenario.Joints: BuildJoints(); break;
                case AgesDemoScenario.Queries: BuildQueries(); break;
                case AgesDemoScenario.Coexistence: BuildCoexistence(); break;
                case AgesDemoScenario.HotSwap: BuildHotSwap(); break;
            }
            World.Build();
            World.Collect();
            if (Mirror != null) Mirror.Mirror();
        }

        void OnDestroy()
        {
            foreach (var o in _owned)
                if (o != null)
                    if (Application.isPlaying) Destroy(o);
                    else DestroyImmediate(o);
        }

        // ---- scripted motion -------------------------------------------------------

        /// <summary>Call once per fixed step, before the world simulates.</summary>
        public void Tick(float dt)
        {
            if (!Built) return;
            Time += dt;
            switch (scenario)
            {
                case AgesDemoScenario.Stacking:
                    if (ballAt > 0 && _balls < 2 && Time >= ballAt + _balls * 3)
                    {
                        // The boxes weigh about 500 kg each, so a ball has to weigh several of them to carry on through.
                        if (_balls++ == 0) Throw("Pyramid ball", new Vector3(21, 2.5f, 0), new Vector3(-22, 3, 0), 8000);
                        else Throw("Tower ball", new Vector3(-21, 4, 0), new Vector3(20, 3.5f, 0), 5000);
                    }
                    break;
                case AgesDemoScenario.Joints:
                    if (Slider != null && Time >= _sliderFlip)
                    {
                        _sliderFlip = Time + 2;
                        bool right = ((int)(Time / 2) & 1) == 0;
                        Slider.SetDriveTarget(new Vector3(right ? 1.8f : -1.8f, 0, 0), Quaternion.identity);
                    }
                    if (!_thrown && Time >= 3)
                    {
                        _thrown = true;
                        var weight = Sphere("Weight", new Vector3(9, 8, 0), 0.5f, Cyan, AgesBodyType.Dynamic);
                        weight.autoMass = false;
                        weight.mass = 40;
                        Activate(weight.gameObject);
                        World.Collect();
                    }
                    break;
                case AgesDemoScenario.Queries:
                    TickQueries();
                    break;
                case AgesDemoScenario.Coexistence:
                    if (_paddle != null && movePaddle)
                    {
                        float x = Mathf.Sin(Time * 0.9f) * 5f;
                        var p = new Vector3(x, 0.5f, 1f);
                        _paddle.transform.position = p;
                        if (Application.isPlaying) _paddle.position = p;
                    }
                    break;
                case AgesDemoScenario.HotSwap:
#if UNITY_EDITOR
                    if (!_swapped && swapAt > 0 && Time >= swapAt)
                    {
                        _swapped = true;
                        // Queued for the next frame boundary; edit-mode drivers call SwapNow.
                        if (Application.isPlaying) Ages.HotSwap.Request(PhysSystem.Name);
                    }
#endif
                    break;
            }
        }

        void Throw(string name, Vector3 from, Vector3 velocity, float mass)
        {
            var ball = Sphere(name, from, 1f, Cyan, AgesBodyType.Dynamic);
            ball.autoMass = false;
            ball.mass = mass;
            ball.initialVelocity = velocity;
            Activate(ball.gameObject);
            World.Collect();
        }

        // ---- scenarios -------------------------------------------------------------

        void BuildStacking()
        {
            // Tall stacks need small steps to converge over many contacts in a row.
            World.substeps = 8;
            Floor(40);
            for (int i = 0; i < 12; i++)
                Box("Tower " + i, new Vector3(-5, 0.5f + i, 0), Quaternion.identity, Vector3.one, i % 2 == 0 ? Amber : Sand, AgesBodyType.Dynamic);
            const int rows = 8;
            const float s = 0.8f;
            for (int row = 0; row < rows; row++)
                for (int i = 0; i < rows - row; i++)
                    Box($"Pyramid {row}-{i}", new Vector3(2 + (i - (rows - row - 1) * 0.5f) * (s + 0.02f), s * 0.5f + row * s, 0),
                        Quaternion.identity, new Vector3(s, s, s), (row + i) % 2 == 0 ? Amber : AmberDark, AgesBodyType.Dynamic);
            ActivateAll();
        }

        void BuildPile()
        {
            Terrain = BowlTerrain(48, 6, 129);
            var ground = UnityEngine.Terrain.CreateTerrainGameObject(Terrain);
            ground.name = "Ground";
            ground.transform.SetParent(_root, false);
            ground.transform.position = new Vector3(-24, 0, -24);
            Remove(ground.GetComponent<TerrainCollider>());
            ground.SetActive(false);
            ground.AddComponent<AgesTerrainCollider>().terrain = Terrain;
            ground.SetActive(true);

            var hull = Gem();
            for (int i = 0; i < bodyCount; i++)
            {
                int x = i % 10, z = i / 10 % 10, y = i / 100;
                var p = new Vector3((x - 4.5f) * 1.15f, 7f + y * 1.15f, (z - 4.5f) * 1.15f) +
                        new Vector3(Next(-0.1f, 0.1f), 0, Next(-0.1f, 0.1f));
                var r = Quaternion.Euler(Next(0, 360), Next(0, 360), Next(0, 360));
                switch (i % 4)
                {
                    case 0:
                        Box("Box " + i, p, r, new Vector3(Next(0.5f, 0.9f), Next(0.5f, 0.9f), Next(0.5f, 0.9f)), Amber, AgesBodyType.Dynamic);
                        break;
                    case 1: Sphere("Sphere " + i, p, Next(0.3f, 0.42f), Sand, AgesBodyType.Dynamic); break;
                    case 2: Capsule("Capsule " + i, p, r, 0.25f, 0.95f, AmberDark, AgesBodyType.Dynamic); break;
                    default: Hull("Gem " + i, p, r, hull, 0.85f, Cyan); break;
                }
            }
            ActivateAll();
        }

        void BuildJoints()
        {
            Floor(40);
            // A chain of 12 ball links released from horizontal.
            const float link = 0.5f;
            var top = new Vector3(-9, 8, 0);
            Box("Chain post", top + new Vector3(-0.2f, 0, 0), Quaternion.identity, Vector3.one * 0.2f, Static, AgesBodyType.Static);
            AgesBody previous = null;
            for (int i = 0; i < 12; i++)
            {
                var body = Box("Link " + i, top + new Vector3(link * (i + 0.5f), 0, 0), Quaternion.identity,
                    new Vector3(link * 0.9f, 0.14f, 0.14f), i % 2 == 0 ? Amber : Sand, AgesBodyType.Dynamic);
                var joint = body.gameObject.AddComponent<AgesJoint>();
                joint.preset = AgesJointPreset.Ball;
                joint.connectedBody = previous;
                // The anchor is in the (scaled) box's local space.
                joint.anchor = new Vector3(-0.5f / 0.9f, 0, 0);
                joint.projection = true;
                body.neverSleep = true;
                Joints.Add(joint);
                Chain.Add(body);
                previous = body;
            }

            // A hinged arm that falls onto its 45 degree limit.
            var arm = Box("Limit arm", new Vector3(-1.5f, 6, 0), Quaternion.identity, new Vector3(2, 0.2f, 0.4f), Amber, AgesBodyType.Dynamic);
            LimitHinge = Hinge(arm, new Vector3(-0.5f, 0, 0), Vector3.forward);
            LimitHinge.useLimits = true;
            LimitHinge.twistLimit = 45;
            arm.neverSleep = true;

            // A motor turning a paddle wheel at 3 rad/s.
            var wheel = Box("Motor wheel", new Vector3(3, 4, 0), Quaternion.identity, new Vector3(3, 0.25f, 0.6f), AmberDark, AgesBodyType.Dynamic);
            MotorHinge = Hinge(wheel, Vector3.zero, Vector3.forward);
            MotorHinge.angularDrive = AgesAngularDrive.TwistAndSwing;
            MotorHinge.targetAngularVelocity = new Vector3(3, 0, 0);
            MotorHinge.angularDamper = 200;
            MotorHinge.driveIsAcceleration = true;
            wheel.neverSleep = true;

            // A driven slider that moves between two ends of its limit.
            Box("Rail", new Vector3(3, 1.2f, 1.2f), Quaternion.identity, new Vector3(4.4f, 0.08f, 0.08f), Static, AgesBodyType.Static);
            var carriage = Box("Slider", new Vector3(3, 1.2f, 0.9f), Quaternion.identity, Vector3.one * 0.5f, Cyan, AgesBodyType.Dynamic);
            Slider = carriage.gameObject.AddComponent<AgesJoint>();
            Slider.preset = AgesJointPreset.Slider;
            Slider.useLimits = true;
            Slider.linearLimit = 2;
            Slider.linearDrive = true;
            Slider.linearSpring = 60;
            Slider.linearDamper = 14;
            Slider.driveIsAcceleration = true;
            carriage.neverSleep = true;
            Joints.Add(Slider);

            // A cone-twist pendulum given a sideways kick.
            var bob = Capsule("Cone pendulum", new Vector3(-4.5f, 4, -2), Quaternion.identity, 0.25f, 1.6f, Sand, AgesBodyType.Dynamic);
            Cone = bob.gameObject.AddComponent<AgesJoint>();
            Cone.preset = AgesJointPreset.ConeTwist;
            Cone.anchor = new Vector3(0, 0.5f, 0);
            Cone.axis = Vector3.down;
            Cone.secondaryAxis = Vector3.right;
            Cone.swing1Limit = Cone.swing2Limit = 35;
            Cone.twistLimit = 20;
            bob.initialVelocity = new Vector3(4, 0, 2.5f);
            bob.neverSleep = true;
            Joints.Add(Cone);

            // A shelf held by a joint that gives way under the weight dropped at 3 s.
            Box("Wall", new Vector3(10.2f, 3, 0), Quaternion.identity, new Vector3(0.4f, 6, 2), Static, AgesBodyType.Static);
            var shelf = Box("Breakable shelf", new Vector3(8.9f, 4, 0), Quaternion.identity, new Vector3(2.2f, 0.15f, 1.4f), Amber, AgesBodyType.Dynamic);
            shelf.autoMass = false;
            shelf.mass = 20;
            Breakable = shelf.gameObject.AddComponent<AgesJoint>();
            Breakable.preset = AgesJointPreset.Fixed;
            Breakable.anchor = new Vector3(0.5f, 0, 0);
            Breakable.breakForce = 1200;
            Breakable.breakTorque = 900;
            shelf.neverSleep = true;
            Joints.Add(Breakable);
            ActivateAll();
        }

        AgesJoint Hinge(AgesBody body, Vector3 anchor, Vector3 axis)
        {
            var joint = body.gameObject.AddComponent<AgesJoint>();
            joint.preset = AgesJointPreset.Hinge;
            joint.anchor = anchor;
            joint.axis = axis;
            joint.secondaryAxis = Vector3.up;
            Joints.Add(joint);
            return joint;
        }

        void BuildQueries()
        {
            Floor(40);
            for (int i = 0; i < 48; i++)
            {
                float angle = i / 48f * Mathf.PI * 2, radius = i % 2 == 0 ? 7f : 11f;
                var p = new Vector3(Mathf.Cos(angle) * radius, 1f, Mathf.Sin(angle) * radius);
                var r = Quaternion.Euler(0, Next(0, 360), 0);
                var type = i % 4 == 0 ? AgesBodyType.Kinematic : AgesBodyType.Static;
                if (i % 3 == 0) Sphere("Target " + i, p, Next(0.4f, 0.9f), Sand, type);
                else if (i % 3 == 1) Box("Target " + i, p, r, new Vector3(Next(0.5f, 1.6f), Next(0.8f, 2f), Next(0.5f, 1.2f)), Amber, type);
                else Capsule("Target " + i, p, r, 0.35f, 2f, AmberDark, type);
            }
            ActivateAll();

            var line = new GameObject("Rays", typeof(MeshFilter), typeof(MeshRenderer));
            line.transform.SetParent(_root, false);
            _rays = new Mesh { name = "Rays" };
            _rays.MarkDynamic();
            _owned.Add(_rays);
            line.GetComponent<MeshFilter>().sharedMesh = _rays;
            var shader = Shader.Find("Universal Render Pipeline/Particles/Unlit") ?? Shader.Find("Sprites/Default");
            var material = new Material(shader);
            _owned.Add(material);
            line.GetComponent<MeshRenderer>().sharedMaterial = material;
            _probe = Visual(PrimitiveType.Sphere, "Probe", new Vector3(0, 1, 0), Quaternion.identity, Vector3.one * 0.8f, Cyan).transform;
        }

        void TickQueries()
        {
            // Kinematic targets bob up and down so hits visibly follow them.
            for (int i = 0; i < Bodies.Count; i += 4)
            {
                var b = Bodies[i];
                if (b.Type != AgesBodyType.Kinematic) continue;
                var p = b.transform.position;
                b.Target(new Vector3(p.x, 1.2f + Mathf.Sin(Time * 1.5f + i) * 0.9f, p.z), b.transform.rotation);
            }

            const int count = 360;
            using var queries = new NativeArray<AgesPhysQuery>(count, Allocator.TempJob);
            using var hits = new NativeArray<AgesPhysHit>(count, Allocator.TempJob);
            using var counts = new NativeArray<uint>(count, Allocator.TempJob);
            var origin = new Vector3(0, 1.1f, 0);
            var q = queries;
            for (int i = 0; i < count; i++)
            {
                float a = (i / (float)count) * Mathf.PI * 2 + Time * 0.25f;
                q[i] = AgesQuery.Ray(origin, new Vector3(Mathf.Cos(a), Mathf.Sin(a * 7 + Time) * 0.05f, Mathf.Sin(a)), 16f);
            }
            AgesPhysics.RaycastBatch(queries, hits, counts, 1, World).Complete();

            if (_rayPoints == null)
            {
                _rayPoints = new Vector3[count * 8];
                _rayColours = new Color[count * 8];
                var indices = new int[count * 8];
                for (int i = 0; i < indices.Length; i++) indices[i] = i;
                _rays.vertices = _rayPoints;
                _rays.SetIndices(indices, MeshTopology.Lines, 0);
            }
            RayHits = 0;
            for (int i = 0; i < count; i++)
            {
                var query = queries[i];
                var dir = query.dir.ToUnity();
                bool hit = counts[i] > 0;
                var end = hit ? hits[i].position.ToUnity() : origin + dir * 16f;
                if (hit) RayHits++;
                int v = i * 8;
                var colour = hit ? Cyan : new Color(0.5f, 0.5f, 0.55f, 0.35f);
                _rayPoints[v] = origin;
                _rayPoints[v + 1] = end;
                // Hit marker: a small cross.
                float s = hit ? 0.09f : 0f;
                _rayPoints[v + 2] = end - Vector3.up * s;
                _rayPoints[v + 3] = end + Vector3.up * s;
                _rayPoints[v + 4] = end - Vector3.right * s;
                _rayPoints[v + 5] = end + Vector3.right * s;
                _rayPoints[v + 6] = end - Vector3.forward * s;
                _rayPoints[v + 7] = end + Vector3.forward * s;
                for (int k = 0; k < 8; k++) _rayColours[v + k] = k < 2 ? colour : Color.white;
            }
            _rays.vertices = _rayPoints;
            _rays.colors = _rayColours;
            _rays.RecalculateBounds();

            // A sphere cast sweeping from above: the ball rests where it would first touch.
            var from = new Vector3(Mathf.Cos(Time * 0.5f) * 7, 8, Mathf.Sin(Time * 0.5f) * 7);
            _probe.position = AgesPhysics.SphereCast(from, 0.4f, Vector3.down, out var landed, 20f)
                ? from + Vector3.down * landed.distance
                : from;
        }

        void BuildCoexistence()
        {
            // Everything green is ordinary Unity PhysX level geometry; AGES sees it only through the mirror.
            Level("Ground", new Vector3(0, -0.5f, 0), Quaternion.identity, new Vector3(24, 1, 16));
            Level("Ramp", new Vector3(-6, 2f, 0), Quaternion.Euler(0, 0, -22), new Vector3(7, 0.4f, 5));
            for (int i = 0; i < 5; i++)
                Level("Step " + i, new Vector3(3.5f + i * 1.2f, 0.25f + i * 0.25f, -3), Quaternion.identity, new Vector3(1.2f, 0.5f + i * 0.5f, 4));
            Level("Back wall", new Vector3(0, 1, 7.5f), Quaternion.identity, new Vector3(24, 2, 0.5f));
            Level("Left wall", new Vector3(-11.5f, 1, 0), Quaternion.identity, new Vector3(0.5f, 2, 16));
            Level("Right wall", new Vector3(11.5f, 1, 0), Quaternion.identity, new Vector3(0.5f, 2, 16));
            Level("Front kerb", new Vector3(0, 0.2f, -7.75f), Quaternion.identity, new Vector3(24, 0.4f, 0.5f));

            var paddle = GameObject.CreatePrimitive(PrimitiveType.Cube);
            paddle.name = "Kinematic paddle (PhysX)";
            paddle.transform.SetParent(_root, false);
            paddle.transform.position = new Vector3(0, 0.5f, 1);
            paddle.transform.localScale = new Vector3(0.6f, 1f, 5f);
            Paint(paddle, new Color(0.15f, 0.5f, 0.3f));
            _paddle = paddle.AddComponent<Rigidbody>();
            _paddle.isKinematic = true;

            for (int i = 0; i < 90; i++)
            {
                var p = new Vector3(-8 + i % 10 * 1.6f + Next(-0.2f, 0.2f), 5 + i / 10 * 0.9f, Next(-3f, 3f));
                var r = Quaternion.Euler(Next(0, 360), Next(0, 360), Next(0, 360));
                if (i % 3 == 0) Sphere("AGES sphere " + i, p, 0.35f, Sand, AgesBodyType.Dynamic);
                else Box("AGES box " + i, p, r, Vector3.one * 0.6f, i % 3 == 1 ? Amber : AmberDark, AgesBodyType.Dynamic);
            }
            Mirror = GetComponent<AgesPhysXMirror>();
            if (Mirror == null) Mirror = gameObject.AddComponent<AgesPhysXMirror>();
            Mirror.mirrorOnStart = false;
            ActivateAll();

            // A few PhysX balls: they hit the level but pass through every AGES body.
            for (int i = 0; i < 6; i++)
            {
                var ball = GameObject.CreatePrimitive(PrimitiveType.Sphere);
                ball.name = "PhysX ball " + i;
                ball.transform.SetParent(_root, false);
                ball.transform.position = new Vector3(-7.5f + i * 0.5f, 6 + i * 1.4f, -1 + i * 0.4f);
                ball.transform.localScale = Vector3.one * 0.9f;
                Paint(ball, PhysXGreen);
                ball.AddComponent<Rigidbody>();
            }
        }

        void BuildHotSwap()
        {
            Floor(30);
            for (int i = 0; i < 200; i++)
            {
                var p = new Vector3((i % 5 - 2) * 1.1f + Next(-0.15f, 0.15f), 3 + i / 25 * 2.2f, (i / 5 % 5 - 2) * 1.1f);
                var r = Quaternion.Euler(Next(0, 360), Next(0, 360), Next(0, 360));
                if (i % 3 == 0) Sphere("Sphere " + i, p, 0.4f, Sand, AgesBodyType.Dynamic);
                else Box("Box " + i, p, r, Vector3.one * 0.75f, i % 3 == 1 ? Amber : AmberDark, AgesBodyType.Dynamic);
            }
            ActivateAll();
        }

        // ---- object helpers --------------------------------------------------------

        float Next(float min, float max) => min + (float)_random.NextDouble() * (max - min);

        static void Remove(Object o)
        {
            if (o == null) return;
            if (Application.isPlaying) Destroy(o);
            else DestroyImmediate(o);
        }

        void Paint(GameObject go, Color colour)
        {
            var renderer = go.GetComponent<MeshRenderer>();
            if (!_materials.TryGetValue(colour, out var m))
            {
                m = new Material(renderer.sharedMaterial) { color = colour };
                if (m.HasProperty("_BaseColor")) m.SetColor("_BaseColor", colour);
                _materials[colour] = m;
                _owned.Add(m);
            }
            renderer.sharedMaterial = m;
        }

        /// <summary>A rendered primitive with no collider of either kind, inactive until Activate.</summary>
        GameObject Visual(PrimitiveType type, string name, Vector3 position, Quaternion rotation, Vector3 scale, Color colour)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            Remove(go.GetComponent<UnityEngine.Collider>());
            go.transform.SetParent(_root, false);
            go.transform.SetPositionAndRotation(position, rotation);
            go.transform.localScale = scale;
            Paint(go, colour);
            return go;
        }

        // Bodies are added while inactive so the world sees body and collider together.
        readonly List<GameObject> _inactive = new List<GameObject>();

        AgesBody Make(GameObject go, AgesBodyType type)
        {
            go.SetActive(false);
            _inactive.Add(go);
            var body = go.AddComponent<AgesBody>();
            body.Type = type;
            body.interpolation = AgesInterpolation.Interpolate;
            Bodies.Add(body);
            return body;
        }

        void Activate(GameObject go)
        {
            go.SetActive(true);
            _inactive.Remove(go);
        }

        void ActivateAll()
        {
            foreach (var go in _inactive) go.SetActive(true);
            _inactive.Clear();
        }

        AgesBody Box(string name, Vector3 position, Quaternion rotation, Vector3 size, Color colour, AgesBodyType type)
        {
            var go = Visual(PrimitiveType.Cube, name, position, rotation, size, colour);
            var body = Make(go, type);
            go.AddComponent<AgesBoxCollider>();
            return body;
        }

        AgesBody Sphere(string name, Vector3 position, float radius, Color colour, AgesBodyType type)
        {
            var go = Visual(PrimitiveType.Sphere, name, position, Quaternion.identity, Vector3.one * radius * 2, colour);
            var body = Make(go, type);
            go.AddComponent<AgesSphereCollider>().radius = 0.5f;
            return body;
        }

        AgesBody Capsule(string name, Vector3 position, Quaternion rotation, float radius, float height, Color colour, AgesBodyType type)
        {
            // Unity's capsule is 2 high with radius 0.5.
            var go = Visual(PrimitiveType.Capsule, name, position, rotation, new Vector3(radius * 2, height * 0.5f, radius * 2), colour);
            var body = Make(go, type);
            var c = go.AddComponent<AgesCapsuleCollider>();
            c.radius = 0.5f;
            c.height = 2f;
            return body;
        }

        AgesBody Hull(string name, Vector3 position, Quaternion rotation, Mesh mesh, float size, Color colour)
        {
            var go = Visual(PrimitiveType.Cube, name, position, rotation, Vector3.one * size, colour);
            go.GetComponent<MeshFilter>().sharedMesh = mesh;
            var body = Make(go, AgesBodyType.Dynamic);
            go.AddComponent<AgesConvexCollider>().mesh = mesh;
            return body;
        }

        void Floor(float size) => Box("Floor", new Vector3(0, -0.5f, 0), Quaternion.identity, new Vector3(size, 1, size), Static, AgesBodyType.Static);

        /// <summary>Unity PhysX level geometry.</summary>
        void Level(string name, Vector3 position, Quaternion rotation, Vector3 size)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name + " (PhysX)";
            go.transform.SetParent(_root, false);
            go.transform.SetPositionAndRotation(position, rotation);
            go.transform.localScale = size;
            Paint(go, new Color(0.3f, 0.5f, 0.38f));
        }

        /// <summary>A flat-shaded octahedron with a unit bounding box.</summary>
        Mesh Gem()
        {
            Vector3[] v = { Vector3.right * 0.5f, Vector3.left * 0.5f, Vector3.up * 0.5f, Vector3.down * 0.5f, Vector3.forward * 0.5f, Vector3.back * 0.5f };
            int[] f = { 2, 4, 0, 2, 0, 5, 2, 5, 1, 2, 1, 4, 3, 0, 4, 3, 5, 0, 3, 1, 5, 3, 4, 1 };
            var points = new Vector3[f.Length];
            var indices = new int[f.Length];
            for (int i = 0; i < f.Length; i++)
            {
                points[i] = v[f[i]];
                indices[i] = i;
            }
            var mesh = new Mesh { name = "Gem", vertices = points, triangles = indices };
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            _owned.Add(mesh);
            return mesh;
        }

        TerrainData BowlTerrain(float size, float height, int resolution)
        {
            var data = new TerrainData { name = "Bowl", heightmapResolution = resolution };
            data.size = new Vector3(size, height, size);
            var heights = new float[resolution, resolution];
            for (int z = 0; z < resolution; z++)
                for (int x = 0; x < resolution; x++)
                {
                    float u = x / (resolution - 1f) * 2 - 1, v = z / (resolution - 1f) * 2 - 1;
                    float bowl = Mathf.Clamp01((u * u + v * v) * 1.4f);
                    float bumps = Mathf.PerlinNoise(x * 0.09f, z * 0.09f) * 0.18f;
                    heights[z, x] = Mathf.Clamp01(bowl * 0.8f + bumps);
                }
            data.SetHeights(0, 0, heights);
            _owned.Add(data);
            return data;
        }
    }
}
