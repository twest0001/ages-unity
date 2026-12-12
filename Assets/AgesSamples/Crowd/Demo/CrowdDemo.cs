// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A small block of two-way pavement: 70 walkers, one obstacle the library does not
// drive, and a crossing that closes at 10 s and opens again at 19 s.
// Blue and green walk opposite ways, red is waiting, yellow is the obstacle.
using System.Collections.Generic;
using Ages.Crowd;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Samples.Crowd
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class CrowdDemo : MonoBehaviour
    {
        public const float Seconds = 30f, CloseAt = 10f, OpenAt = 19f;
        const int Count = 70;

        public Camera View { get; private set; }
        public CrowdWorld World { get; private set; }

        // What the run is judged on.
        public float Time01 { get; private set; }
        public float MinSpacing { get; private set; } = float.MaxValue;
        public float MinQueueSpacing { get; private set; } = float.MaxValue;
        public float MinClearance { get; private set; } = float.MaxValue;
        public float MaxOutside { get; private set; }
        public int MostWaiting { get; private set; }
        public int WaitingBeforeClose { get; private set; }
        public int WaitingAtEnd { get; private set; }
        public int Alive { get; private set; }
        public float SpeedSum { get; private set; }
        public int SpeedSamples { get; private set; }

        AgesCrowdAgent[] _agents;
        Renderer[][] _body;
        Transform[] _walkers;
        LaneGate _gate;
        Transform _visitor;
        Material _blue, _green, _red, _lampRed, _lampGreen, _lampOff;
        readonly List<Renderer> _redLamps = new List<Renderer>(), _greenLamps = new List<Renderer>();
        bool[] _forward, _waiting;
        float _noteClearance = 9;

        void Start()
        {
            _blue = Paint(new Color(0.12f, 0.36f, 0.85f));
            _green = Paint(new Color(0.08f, 0.6f, 0.3f));
            _red = Paint(new Color(0.9f, 0.14f, 0.08f));
            _lampRed = Glow(new Color(1f, 0.1f, 0.05f));
            _lampGreen = Glow(new Color(0.1f, 1f, 0.25f));
            _lampOff = Paint(new Color(0.08f, 0.08f, 0.08f));
            BuildStage();
            BuildLanes();
            BuildAgents();
        }

        static Material Paint(Color colour, float smoothness = 0.2f)
        {
            var m = new Material(GraphicsSettings.currentRenderPipeline.defaultShader) { color = colour };
            m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        static Material Glow(Color colour)
        {
            var m = Paint(colour);
            m.EnableKeyword("_EMISSION");
            m.SetColor("_EmissionColor", colour * 1.5f);
            return m;
        }

        Renderer Shape(PrimitiveType type, Vector3 position, Vector3 scale, Material material, Transform parent = null)
        {
            var go = GameObject.CreatePrimitive(type);
            DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent != null ? parent : transform, false);
            go.transform.localPosition = position;
            go.transform.localScale = scale;
            var r = go.GetComponent<Renderer>();
            r.sharedMaterial = material;
            return r;
        }

        void Box(float x, float y, float z, float sx, float sy, float sz, Material m) =>
            Shape(PrimitiveType.Cube, new Vector3(x, y, z), new Vector3(sx, sy, sz), m);

        void BuildStage()
        {
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.transform.SetParent(transform, false);
            sun.type = LightType.Directional;
            sun.intensity = 1.25f;
            sun.color = new Color(1f, 0.95f, 0.86f);
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(46f, -38f, 0f);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.45f, 0.49f, 0.56f);

            View = new GameObject("Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            View.transform.SetParent(transform, false);
            View.transform.position = new Vector3(3f, 27f, -29f);
            View.transform.LookAt(new Vector3(1f, 0f, -1.2f));
            View.fieldOfView = 33f;
            View.farClipPlane = 200f;
            View.clearFlags = CameraClearFlags.SolidColor;
            View.backgroundColor = new Color(0.55f, 0.65f, 0.78f);
            View.gameObject.AddComponent<CrowdViewer>();

            var ground = Paint(new Color(0.27f, 0.3f, 0.27f), 0f);
            var pavement = Paint(new Color(0.66f, 0.65f, 0.61f), 0f);
            var road = Paint(new Color(0.13f, 0.14f, 0.16f), 0f);
            var white = Paint(new Color(0.92f, 0.92f, 0.9f), 0f);
            var pole = Paint(new Color(0.15f, 0.16f, 0.17f), 0.4f);
            Box(0, -0.55f, 0, 120, 1, 90, ground);
            Box(0, -0.05f, 8, 32.4f, 0.1f, 4.4f, pavement);
            Box(0, -0.05f, -8, 32.4f, 0.1f, 4.4f, pavement);
            Box(-14, -0.05f, 0, 4.4f, 0.1f, 11.6f, pavement);
            Box(14, -0.05f, 4.4f, 4.4f, 0.1f, 2.8f, pavement);
            Box(14, -0.05f, -4.4f, 4.4f, 0.1f, 2.8f, pavement);
            Box(18, -0.045f, 0, 26, 0.1f, 6, road);
            for (float x = 12.2f; x < 16f; x += 0.8f) Box(x, 0.012f, 0, 0.45f, 0.004f, 5.8f, white);

            // Low buildings inside the block, so no pavement is hidden from the camera.
            var walls = new[] { Paint(new Color(0.72f, 0.5f, 0.38f)), Paint(new Color(0.55f, 0.62f, 0.68f)), Paint(new Color(0.8f, 0.74f, 0.6f)) };
            Box(-7.5f, 1.4f, 1.2f, 6.5f, 2.8f, 6.5f, walls[0]);
            Box(0.2f, 0.9f, -1.5f, 6f, 1.8f, 5f, walls[1]);
            Box(0.2f, 1.7f, 3.4f, 6f, 3.4f, 2.8f, walls[2]);
            Box(7.2f, 1.2f, 0.4f, 5f, 2.4f, 7f, walls[0]);

            foreach (float z in new[] { -3.3f, 3.3f })
            {
                Shape(PrimitiveType.Cylinder, new Vector3(16.7f, 1.4f, z), new Vector3(0.18f, 1.4f, 0.18f), pole);
                Box(16.7f, 3.2f, z, 0.6f, 1.1f, 0.6f, pole);
                _redLamps.Add(Shape(PrimitiveType.Sphere, new Vector3(16.7f, 3.45f, z - 0.3f), Vector3.one * 0.42f, _lampOff));
                _greenLamps.Add(Shape(PrimitiveType.Sphere, new Vector3(16.7f, 2.95f, z - 0.3f), Vector3.one * 0.42f, _lampGreen));
            }
        }

        void BuildLanes()
        {
            var profile = ScriptableObject.CreateInstance<LaneProfile>();
            profile.lanes = new List<LaneProfile.Lane>
            {
                new LaneProfile.Lane { width = 1.8f, direction = LaneDirection.Forward, tags = 1 },
                new LaneProfile.Lane { width = 1.8f, direction = LaneDirection.Backward, tags = 1 },
            };
            var builder = new GameObject("Lane Graph").AddComponent<LaneGraphBuilder>();
            builder.transform.SetParent(transform, false);
            builder.output = ScriptableObject.CreateInstance<LaneGraphAsset>();
            // Shape order is zone order: the crossing is zone 0.
            var crossing = Street(builder, profile, "Crossing", new Vector3(14, 0, 3), new Vector3(14, 0, -3));
            Street(builder, profile, "Block", new Vector3(14, 0, -3), new Vector3(14, 0, -8), new Vector3(-14, 0, -8),
                   new Vector3(-14, 0, 8), new Vector3(14, 0, 8), new Vector3(14, 0, 3));
            builder.Cook();

            World = new GameObject("Crowd World").AddComponent<CrowdWorld>();
            World.transform.SetParent(transform, false);
            World.graph = builder.output;
            World.capacity = 256;
            World.lodDistances = new Vector3(80, 120, 200); // all of the block updates every frame
            World.Create();

            _gate = World.gameObject.AddComponent<LaneGate>();
            _gate.world = World;
            _gate.builder = builder;
            _gate.shape = crossing;
        }

        static LaneShape Street(LaneGraphBuilder builder, LaneProfile profile, string name, params Vector3[] points)
        {
            var shape = new GameObject(name).AddComponent<LaneShape>();
            shape.transform.SetParent(builder.transform, false);
            shape.profile = profile;
            shape.points = new List<LaneShape.Point>();
            foreach (var p in points) shape.points.Add(new LaneShape.Point { position = p });
            return shape;
        }

        // Body, head and a nose that shows which way the walker faces.
        Transform Person(string name, Material body, Material skin, float scale, out Renderer[] tinted)
        {
            var root = new GameObject(name).transform;
            root.SetParent(transform, false);
            var torso = Shape(PrimitiveType.Capsule, new Vector3(0, 0.7f, 0), new Vector3(0.6f, 0.7f, 0.45f), body, root);
            Shape(PrimitiveType.Sphere, new Vector3(0, 1.6f, 0), Vector3.one * 0.4f, skin, root);
            Shape(PrimitiveType.Cube, new Vector3(0, 1.6f, 0.22f), new Vector3(0.1f, 0.1f, 0.18f), skin, root);
            var shoulders = Shape(PrimitiveType.Cube, new Vector3(0, 1.15f, 0), new Vector3(0.74f, 0.18f, 0.3f), body, root);
            tinted = new[] { torso, shoulders };
            root.localScale = Vector3.one * scale;
            return root;
        }

        void BuildAgents()
        {
            var type = ScriptableObject.CreateInstance<CrowdAgentType>();
            type.speedVariance = 0.15f;
            type.Register();

            var system = CrowdSystem.Handle;
            system.Complete();
            var info = new AgesCrowdGraphInfo { size = (uint)sizeof(AgesCrowdGraphInfo), version = AgesCrowdH.AGES_CROWD_GRAPH_INFO_VERSION };
            AgesCore.Check(system.Api.graph_info(system.Context, World.graph.Id, &info), "graph_info");
            var lanes = new AgesCrowdLaneInfo[info.lane_count];
            float total = 0;
            for (uint i = 0; i < info.lane_count; i++)
            {
                AgesCrowdLaneInfo li;
                AgesCore.Check(system.Api.lane_info(system.Context, World.graph.Id, i, &li), "lane_info");
                lanes[i] = li;
                total += li.length;
            }

            var descs = new AgesCrowdAgentDesc[Count];
            _forward = new bool[Count];
            for (int i = 0; i < Count; i++)
            {
                // Evenly spaced over the whole lane length, so no two start together.
                float at = total * (i + 0.5f) / Count;
                uint lane = 0;
                while (lane + 1 < lanes.Length && at > lanes[lane].length) at -= lanes[lane++].length;
                descs[i] = new AgesCrowdAgentDesc
                {
                    type_id = type.Id, user = (ulong)i, lane = lane, distance = at,
                    goal = new AgesCrowdGoal { kind = AgesCrowdH.AGES_CROWD_GOAL_WANDER },
                };
                _forward[i] = lane % 2 == 0;
            }
            _agents = World.CreateAgents(descs);

            var skin = Paint(new Color(0.85f, 0.66f, 0.52f));
            _walkers = new Transform[Count];
            _body = new Renderer[Count][];
            for (int i = 0; i < Count; i++)
                _walkers[i] = Person("Walker " + i, _forward[i] ? _blue : _green, skin, 1f, out _body[i]);

            _visitor = Person("Visitor", Paint(new Color(1f, 0.78f, 0.05f)), skin, 1.3f, out _);
            _visitor.position = VisitorAt(0);
            _visitor.gameObject.AddComponent<CrowdObstacle>().radius = 0.5f;
        }

        // Walks the near pavement from 1 s to 22 s, then stands at the far end.
        static Vector3 VisitorAt(float t)
        {
            const float speed = 24.5f / 21f;
            float x = -12.5f + Mathf.Clamp(t - 1f, 0f, 21f) * speed;
            return new Vector3(x, 0, -8);
        }

        void Update()
        {
            if (_agents == null) return;
            Time01 += Time.deltaTime;
            _visitor.position = VisitorAt(Time01);
            _visitor.rotation = Quaternion.Euler(0, 90, 0);

            bool open = Time01 < CloseAt || Time01 >= OpenAt;
            _gate.open = open;
            foreach (var r in _redLamps) r.sharedMaterial = open ? _lampOff : _lampRed;
            foreach (var r in _greenLamps) r.sharedMaterial = open ? _lampGreen : _lampOff;
        }

        /// <summary>Poses the walkers from the finished frame and records what the run is judged on.</summary>
        public void Present()
        {
            if (_agents == null) return;
            World.FinishFrame();
            var positions = new Vector3[Count];
            _waiting ??= new bool[Count];
            int waiting = 0, alive = 0;
            for (int i = 0; i < Count; i++)
            {
                if (!World.TryGetState(_agents[i], out var s)) continue;
                alive++;
                var p = CrowdSystem.Vec(s.position);
                positions[i] = p;
                _walkers[i].SetPositionAndRotation(p, new Quaternion(s.rotation.x, s.rotation.y, s.rotation.z, s.rotation.w));
                bool waits = (s.flags & AgesCrowdH.AGES_CROWD_AGENT_WAITING) != 0;
                _waiting[i] = waits;
                if (waits) waiting++;
                var material = waits ? _red : _forward[i] ? _blue : _green;
                foreach (var r in _body[i]) r.sharedMaterial = material;
                if (!waits) { SpeedSum += CrowdSystem.Vec(s.velocity).magnitude; SpeedSamples++; }

                MaxOutside = Mathf.Max(MaxOutside, Outside(p));
                float clearance = Vector3.Distance(p, _visitor.position);
                if (clearance < _noteClearance - 0.1f && clearance < 0.7f)
                {
                    _noteClearance = clearance;
                    Debug.Log($"crowd note: t {Time01:0.00} walker {i} is {clearance:0.00} m from the obstacle at {p}, waiting {waits}, speed {CrowdSystem.Vec(s.velocity).magnitude:0.00}");
                }
                MinClearance = Mathf.Min(MinClearance, clearance);
            }
            for (int i = 0; i < Count; i++)
                for (int j = i + 1; j < Count; j++)
                {
                    float gap = Vector3.Distance(positions[i], positions[j]);
                    // Walkers stopped together at a closed lane's end share one stop point until
                    // waiting slots exist (milestone 2): their spacing is reported, not judged.
                    if (_waiting[i] && _waiting[j]) { MinQueueSpacing = Mathf.Min(MinQueueSpacing, gap); continue; }
                    MinSpacing = Mathf.Min(MinSpacing, gap);
                }
            Alive = alive;
            MostWaiting = Mathf.Max(MostWaiting, waiting);
            if (Time01 < CloseAt) WaitingBeforeClose = Mathf.Max(WaitingBeforeClose, waiting);
            WaitingAtEnd = waiting;
        }

        // How far a walker's centre is off the walkable surface: the four pavement slabs
        // of BuildStage, the right-hand one including the crossing over the road.
        static float Outside(Vector3 p) => Mathf.Min(
            Mathf.Min(FromBox(p, -16.2f, 16.2f, 5.8f, 10.2f), FromBox(p, -16.2f, 16.2f, -10.2f, -5.8f)),
            Mathf.Min(FromBox(p, -16.2f, -11.8f, -5.8f, 5.8f), FromBox(p, 11.8f, 16.2f, -5.8f, 5.8f)));

        static float FromBox(Vector3 p, float x0, float x1, float z0, float z1) =>
            new Vector2(Mathf.Max(0, x0 - p.x, p.x - x1), Mathf.Max(0, z0 - p.z, p.z - z1)).magnitude;

        public IEnumerable<(bool ok, string what)> Results()
        {
            float speed = SpeedSamples > 0 ? SpeedSum / SpeedSamples : 0;
            yield return (Alive == Count, $"all agents alive: {Alive} of {Count}");
            yield return (speed > 1f, $"walking speed, mean of those not waiting: {speed:0.00} m/s");
            yield return (MinSpacing > 0.25f, $"closest two agents that are not both waiting: {MinSpacing:0.00} m (waiting pair, reported only: {MinQueueSpacing:0.00} m)");
            yield return (MinClearance > 0.3f, $"closest agent to the obstacle: {MinClearance:0.00} m");
            yield return (MaxOutside < 0.05f, $"farthest off the pavement or crossing: {MaxOutside:0.00} m");
            yield return (WaitingBeforeClose == 0, $"waiting before the crossing closes: {WaitingBeforeClose}");
            yield return (MostWaiting >= 5, $"most waiting while closed: {MostWaiting}");
            yield return (WaitingAtEnd == 0, $"waiting at the end: {WaitingAtEnd}");
        }
    }
}
