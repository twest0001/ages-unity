// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A walled yard with two gaps. Two teams cross it in opposite directions; at 10 s a block drops
// into one gap (a NavObstacle: the tiles around it rebuild and agents re-plan), at 22 s it lifts.
// The teal surface is the navmesh as the native library built it.
using System.Collections.Generic;
using Ages.Nav;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace Ages.Samples.Nav
{
    public sealed unsafe class NavDemo : MonoBehaviour
    {
        public const float HalfX = 20f, HalfZ = 13f;
        const int IgnoreLayer = 2;
        const int PerTeam = 18;

        public float DoorCloseAt = 10f, DoorOpenAt = 22f;
        /// <summary>Builds the yard when Play starts (the sample scene sets it; the recorder builds by hand).</summary>
        public bool buildOnStart;
        public float Time_;
        public NavWorld World { get; private set; }
        public NavSurface Surface { get; private set; }
        public int Arrivals { get; private set; }
        public int OffMesh { get; private set; }   // agent frames further than 0.4 m from the navmesh
        public int InWall { get; private set; }    // agent frames with the centre inside a wall or pillar
        public float WorstOffMesh { get; private set; }
        public const float TripLimit = 40f, StallLimit = 2f;
        public int TripsReached { get; private set; }     // trips that ended at (or within 2 m of) the goal
        public int TripsFailed { get; private set; }      // trips that ended blocked or short of the goal
        public int TripsTimedOut { get; private set; }    // trips still running after TripLimit seconds
        public int FirstTripsReached { get; private set; } // agents whose first trip reached its goal
        public float LongestStall { get; private set; }   // seconds an agent on the move stayed within 0.3 m
        public int StalledAgents { get; private set; }    // agents that stalled longer than StallLimit
        public float LongestFirstTrip { get; private set; }
        public bool ShowPaths { get; set; }
        public const float ProgressNeeded = 0.3f, ProgressWindow = 1.5f;
        public int StuckAgents { get; private set; }     // agents flagged at least once: remaining distance did not drop 0.3 m in 1.5 s
        public int StuckFlags { get; private set; }      // flags raised in the whole run
        readonly List<float> _bestRemaining = new List<float>(), _bestTime = new List<float>(), _stuckTotal = new List<float>();
        readonly List<bool> _stuckNow = new List<bool>(), _everStuck = new List<bool>();
        readonly List<string> _stuckWhere = new List<string>();

        readonly List<NavAgent> _agents = new List<NavAgent>();
        readonly List<int> _team = new List<int>();
        readonly List<Bounds> _solids = new List<Bounds>();
        readonly List<float> _assigned = new List<float>();
        readonly List<Vector3> _goal = new List<Vector3>();
        readonly List<Vector3> _ref = new List<Vector3>();
        readonly List<float> _refTime = new List<float>();
        readonly List<bool> _stalled = new List<bool>(), _timedOut = new List<bool>(), _firstDone = new List<bool>();
        readonly List<LineRenderer> _lines = new List<LineRenderer>();
        readonly List<Vector3> _pathBuffer = new List<Vector3>();
        Material _lineBlue, _lineOrange;
        Transform _door;
        Mesh _overlay;
        float _overlayAt = -1f;
        Material _blue, _orange;
        System.Random _rng = new System.Random(7);

        public IReadOnlyList<NavAgent> Agents => _agents;

        void Start()
        {
            if (buildOnStart && World == null) Build();
        }

        public void Build()
        {
            var root = new GameObject("Nav Demo");
            root.SetActive(false);
            var type = ScriptableObject.CreateInstance<NavAgentType>();
            type.cellSize = 0.15f;
            type.cellHeight = 0.1f;
            World = root.AddComponent<NavWorld>();
            World.agentType = type;
            Surface = root.AddComponent<NavSurface>();
            Surface.world = World;
            Surface.layers = ~(1 << IgnoreLayer);
            root.SetActive(true);

            var floorMat = Lit(new Color(0.16f, 0.17f, 0.2f));
            var wallMat = Lit(new Color(0.72f, 0.7f, 0.66f));
            var floor = Box("Floor", root.transform, new Vector3(0, -0.1f, 0), new Vector3(HalfX * 2, 0.2f, HalfZ * 2), floorMat, 0);
            // Dividing wall at x = 0 with gaps at z = -6 and z = +6.
            Wall(root.transform, 0f, -10.25f, 5.5f, wallMat);
            Wall(root.transform, 0f, 0f, 9f, wallMat);
            Wall(root.transform, 0f, 10.25f, 5.5f, wallMat);
            // Pillars on both sides.
            foreach (var p in new[] { new Vector2(-8, 1), new Vector2(-8, -9), new Vector2(-12, 7), new Vector2(8, -1), new Vector2(8, 9), new Vector2(12, -7) })
                Pillar(root.transform, p, wallMat);
            // The block over the +z gap, lifted out of the way.
            var door = Box("Door", root.transform, new Vector3(0, 6f, 6f), new Vector3(0.6f, 2.5f, 3f), Lit(new Color(0.9f, 0.25f, 0.2f)), IgnoreLayer);
            _door = door.transform;
            var hole = door.AddComponent<NavObstacle>();
            hole.surface = Surface;
            hole.center = Vector3.zero;
            hole.size = new Vector3(1f, 1.2f, 1f); // local: the cube's scale is (0.6, 2.5, 3)

            var result = Surface.Bake();
            Debug.Log($"nav demo bake: {result.tiles_built} tiles built, {result.tiles_failed} failed");

            _blue = Lit(new Color(0.25f, 0.55f, 1f));
            _orange = Lit(new Color(1f, 0.6f, 0.15f));
            _lineBlue = Unlit(new Color(0.55f, 0.85f, 1f));
            _lineOrange = Unlit(new Color(1f, 0.85f, 0.4f));
            for (int i = 0; i < PerTeam * 2; i++) AddAgent(i % 2);
            var overlay = new GameObject("Navmesh");
            overlay.layer = IgnoreLayer;
            overlay.transform.SetParent(root.transform);
            _overlay = new Mesh { name = "NavmeshOverlay", indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
            overlay.AddComponent<MeshFilter>().sharedMesh = _overlay;
            var mat = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
            mat.SetColor("_BaseColor", new Color(0.1f, 0.75f, 0.7f));
            overlay.AddComponent<MeshRenderer>().sharedMaterial = mat;
            RefreshOverlay();
        }

        void Wall(Transform parent, float x, float zCenter, float length, Material m)
        {
            var go = Box("Wall", parent, new Vector3(x, 1.25f, zCenter), new Vector3(0.6f, 2.5f, length), m, IgnoreLayer);
            var hole = go.AddComponent<NavObstacle>();
            hole.size = new Vector3(1f, 1.2f, 1f);
            _solids.Add(new Bounds(go.transform.position, go.transform.localScale));
        }

        void Pillar(Transform parent, Vector2 p, Material m)
        {
            var go = Box("Pillar", parent, new Vector3(p.x, 1f, p.y), new Vector3(1.6f, 2f, 1.6f), m, IgnoreLayer);
            var hole = go.AddComponent<NavObstacle>();
            hole.size = new Vector3(1f, 1.5f, 1f);
            _solids.Add(new Bounds(go.transform.position, go.transform.localScale));
        }

        GameObject Box(string name, Transform parent, Vector3 pos, Vector3 scale, Material m, int layer)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.layer = layer;
            go.transform.SetParent(parent);
            go.transform.position = pos;
            go.transform.localScale = scale;
            go.GetComponent<MeshRenderer>().sharedMaterial = m;
            Destroy(go.GetComponent<BoxCollider>());
            return go;
        }

        static Material Unlit(Color c)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
            m.SetColor("_BaseColor", c);
            return m;
        }

        static Material Lit(Color c)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            m.SetColor("_BaseColor", c);
            m.SetFloat("_Smoothness", 0.25f);
            return m;
        }

        Vector3 Spot(int team, bool start)
        {
            // Team 0 starts on the left and aims right; the other way for team 1. Only points on the navmesh.
            bool left = (team == 0) == start;
            var p = Vector3.zero;
            for (int tries = 0; tries < 40; tries++)
            {
                float x = (left ? -1f : 1f) * (12.5f + (float)_rng.NextDouble() * 5.5f);
                float z = ((float)_rng.NextDouble() * 2f - 1f) * 11f;
                p = new Vector3(x, 0f, z);
                if (World.TrySamplePosition(p, new Vector3(0.05f, 1f, 0.05f), out var on)) return on;
            }
            return p;
        }

        void AddAgent(int team)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            go.name = $"Agent {_agents.Count}";
            go.layer = IgnoreLayer;
            Destroy(go.GetComponent<CapsuleCollider>());
            go.transform.localScale = new Vector3(0.7f, 0.9f, 0.7f);
            go.GetComponent<MeshRenderer>().sharedMaterial = team == 0 ? _blue : _orange;
            go.transform.SetParent(World.transform);
            go.transform.position = Spot(team, true) + Vector3.up * 0.9f;
            var agent = go.AddComponent<NavAgent>();
            agent.world = World;
            agent.baseOffset = 0.9f;
            agent.maxSpeed = 3f + (float)_rng.NextDouble();
            agent.Join();
            var goal = Spot(team, false);
            agent.MoveTo(goal);
            _goal.Add(goal);
            _ref.Add(agent.Position);
            _refTime.Add(0f);
            _stalled.Add(false);
            _timedOut.Add(false);
            _firstDone.Add(false);
            _bestRemaining.Add(float.MaxValue);
            _bestTime.Add(0f);
            _stuckTotal.Add(0f);
            _stuckNow.Add(false);
            _everStuck.Add(false);
            _stuckWhere.Add("");
            var line = new GameObject("Path").AddComponent<LineRenderer>();
            line.transform.SetParent(go.transform);
            line.gameObject.layer = IgnoreLayer;
            line.widthMultiplier = 0.16f;
            line.useWorldSpace = true;
            line.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
            line.sharedMaterial = team == 0 ? _lineBlue : _lineOrange;
            line.enabled = false;
            _lines.Add(line);
            _agents.Add(agent);
            _team.Add(team);
            _assigned.Add(0f);
        }

        void Update()
        {
            Time_ += UnityEngine.Time.deltaTime;
            // The block: 1 s down at DoorCloseAt, 1 s up at DoorOpenAt.
            float y = 6f;
            if (Time_ >= DoorCloseAt) y = Mathf.Lerp(6f, 1.25f, Mathf.Clamp01(Time_ - DoorCloseAt));
            if (Time_ >= DoorOpenAt) y = Mathf.Lerp(1.25f, 6f, Mathf.Clamp01(Time_ - DoorOpenAt));
            if (_door != null) _door.position = new Vector3(0, y, 6f);

            for (int i = 0; i < _agents.Count; i++)
            {
                var a = _agents[i];
                Track(i, a);
                if (Time_ - _assigned[i] < 0.5f || a.Status != AgesNavH.AGES_NAV_STATUS_IDLE) continue;
                // The trip ended: it counts only if the agent is at its goal (crowded goals leave 1-2 m).
                var here = a.Position;
                float left = Vector2.Distance(new Vector2(here.x, here.z), new Vector2(_goal[i].x, _goal[i].z));
                bool reached = a.Result == AgesNavH.AGES_NAV_RESULT_SUCCESS || left < 2f;
                if (reached) { TripsReached++; Arrivals++; } else TripsFailed++;
                if (!_firstDone[i])
                {
                    _firstDone[i] = true;
                    if (reached) FirstTripsReached++;
                    LongestFirstTrip = Mathf.Max(LongestFirstTrip, Time_ - _assigned[i]);
                }
                _team[i] = 1 - _team[i];
                _goal[i] = Spot(_team[i], false);
                a.MoveTo(_goal[i]);
                _assigned[i] = Time_;
                _timedOut[i] = false;
                _ref[i] = a.Position;
                _refTime[i] = Time_;
                a.GetComponent<MeshRenderer>().sharedMaterial = _team[i] == 0 ? _blue : _orange;
                _lines[i].sharedMaterial = _team[i] == 0 ? _lineBlue : _lineOrange;
            }
            CheckAgents();
            if (Time_ - _overlayAt > 0.2f) RefreshOverlay();
            if (ShowPaths) RefreshPaths();
        }

        // Progress of one agent: it must leave a 0.3 m circle within StallLimit seconds while it is on a trip,
        // and finish the trip within TripLimit seconds.
        void Track(int i, NavAgent a)
        {
            if (a.Status == AgesNavH.AGES_NAV_STATUS_IDLE)
            {
                _ref[i] = a.Position; _refTime[i] = Time_;
                _bestRemaining[i] = float.MaxValue; _bestTime[i] = Time_; _stuckNow[i] = false;
                return;
            }
            // Progress along the path: remaining distance must drop 0.3 m within 1.5 s.
            float rem = a.RemainingDistance;
            if (_bestRemaining[i] == float.MaxValue || rem <= _bestRemaining[i] - ProgressNeeded) { _bestRemaining[i] = rem; _bestTime[i] = Time_; _stuckNow[i] = false; }
            else if (Time_ - _bestTime[i] > ProgressWindow)
            {
                if (!_stuckNow[i])
                {
                    _stuckNow[i] = true;
                    StuckFlags++;
                    if (!_everStuck[i]) { _everStuck[i] = true; StuckAgents++; }
                    var p = a.Position;
                    if (_stuckWhere[i].Length < 400) _stuckWhere[i] += $" [t {Time_:0.0} at ({p.x:0.0},{p.z:0.0}) goal ({_goal[i].x:0.0},{_goal[i].z:0.0}) rem {rem:0.0} st {a.Status}]";
                }
                _stuckTotal[i] += UnityEngine.Time.deltaTime;
            }
            if (Vector3.Distance(a.Position, _ref[i]) > 0.3f) { _ref[i] = a.Position; _refTime[i] = Time_; }
            float stall = Time_ - _refTime[i];
            LongestStall = Mathf.Max(LongestStall, stall);
            if (stall > StallLimit && !_stalled[i]) { _stalled[i] = true; StalledAgents++; }
            if (Time_ - _assigned[i] > TripLimit && !_timedOut[i]) { _timedOut[i] = true; TripsTimedOut++; }
        }

        /// <summary>Draws every agent's remaining path (the corners it is steering to) as a line.</summary>
        public void RefreshPaths()
        {
            for (int i = 0; i < _agents.Count; i++)
            {
                var line = _lines[i];
                _pathBuffer.Clear();
                _agents[i].ReadPath(_pathBuffer);
                line.enabled = ShowPaths && _pathBuffer.Count > 1;
                if (!line.enabled) continue;
                line.positionCount = _pathBuffer.Count + 1;
                line.SetPosition(0, _agents[i].Position + Vector3.up * 0.1f);
                for (int k = 0; k < _pathBuffer.Count; k++) line.SetPosition(k + 1, _pathBuffer[k] + Vector3.up * 0.1f);
            }
        }

        /// <summary>Per-agent stuck report for the log.</summary>
        public string StuckReport()
        {
            var sb = new System.Text.StringBuilder();
            for (int i = 0; i < _agents.Count; i++)
                if (_everStuck[i]) sb.AppendLine($"  agent {i} stuck {_stuckTotal[i]:0.0} s{_stuckWhere[i]}");
            return sb.ToString();
        }

        /// <summary>Debug view: agents that were ever flagged stuck turn red.</summary>
        public void MarkStuck()
        {
            var red = Lit(new Color(1f, 0.05f, 0.05f));
            for (int i = 0; i < _agents.Count; i++)
                if (_everStuck[i]) _agents[i].GetComponent<MeshRenderer>().sharedMaterial = red;
        }

        public void HidePaths()
        {
            ShowPaths = false;
            foreach (var l in _lines) l.enabled = false;
        }

        void CheckAgents()
        {
            foreach (var a in _agents)
            {
                var p = a.Position;
                foreach (var b in _solids)
                    if (b.Contains(new Vector3(p.x, b.center.y, p.z))) InWall++;
                if (!World.TrySamplePosition(p, new Vector3(0.4f, 1.5f, 0.4f), out var near)) OffMesh++;
                else WorstOffMesh = Mathf.Max(WorstOffMesh, Vector2.Distance(new Vector2(p.x, p.z), new Vector2(near.x, near.z)));
            }
        }

        /// <summary>A path across the dividing wall must cross it inside a gap (z -6 or +6, 3 m wide), and not through the closed one.</summary>
        public string DoorwayCheck(bool doorClosed)
        {
            var path = new List<Vector3>();
            var from = new Vector3(-10f, 0f, doorClosed ? 6f : 0f);
            var to = new Vector3(10f, 0f, doorClosed ? 6f : 0f);
            if (!World.TryFindPath(from, to, path, out _)) return "no path across the wall";
            for (int i = 1; i < path.Count; i++)
            {
                var a = path[i - 1];
                var b = path[i];
                if ((a.x < 0f) == (b.x < 0f)) continue;
                float z = Mathf.Lerp(a.z, b.z, (0f - a.x) / (b.x - a.x));
                bool gap1 = z > -7.4f && z < -4.6f, gap2 = z > 4.6f && z < 7.4f;
                if (!(gap1 || gap2)) return $"crosses the wall at z {z:0.0}, not in a gap";
                if (doorClosed && gap2) return $"crosses through the closed gap at z {z:0.0}";
                return null;
            }
            return "path never crosses x = 0";
        }

        void RefreshOverlay()
        {
            _overlayAt = Time_;
            var api = NavWorld.System.Api;
            var info = World.Info;
            var verts = new List<Vector3>();
            var tris = new List<int>();
            if (info.tile_count > 0)
            {
                using var tiles = new NativeArray<AgesNavTileInfo>((int)info.tile_count, Allocator.Temp);
                uint count = 0;
                if (api.tiles_read(NavWorld.System.Context, World.Handle, 0, AgesCore.View(tiles), &count) < 0) return;
                for (int t = 0; t < count && t < tiles.Length; t++)
                {
                    var coord = tiles[t].coord;
                    var emptyV = new AgesView { stride = (uint)sizeof(AgesVec3) };
                    var emptyT = new AgesView { stride = (uint)sizeof(AgesNavTriangle) };
                    uint vc = 0, tc = 0;
                    api.tile_read_mesh(NavWorld.System.Context, World.Handle, &coord, emptyV, emptyT, &vc, &tc);
                    if (vc == 0 || tc == 0) continue;
                    using var v = new NativeArray<AgesVec3>((int)vc, Allocator.Temp);
                    using var tr = new NativeArray<AgesNavTriangle>((int)tc, Allocator.Temp);
                    if (api.tile_read_mesh(NavWorld.System.Context, World.Handle, &coord, AgesCore.View(v), AgesCore.View(tr), &vc, &tc) < 0) continue;
                    int baseIndex = verts.Count;
                    for (int i = 0; i < v.Length; i++) verts.Add(new Vector3(v[i].x, v[i].y + 0.03f, v[i].z));
                    for (int i = 0; i < tr.Length; i++)
                    {
                        // Wound so the face looks up whichever way the mapping runs.
                        var p0 = verts[baseIndex + (int)tr[i].v0];
                        var p1 = verts[baseIndex + (int)tr[i].v1];
                        var p2 = verts[baseIndex + (int)tr[i].v2];
                        bool up = Vector3.Cross(p1 - p0, p2 - p0).y > 0;
                        tris.Add(baseIndex + (int)tr[i].v0);
                        tris.Add(baseIndex + (int)(up ? tr[i].v1 : tr[i].v2));
                        tris.Add(baseIndex + (int)(up ? tr[i].v2 : tr[i].v1));
                    }
                }
            }
            _overlay.Clear();
            _overlay.SetVertices(verts);
            _overlay.SetTriangles(tris, 0);
            _overlay.RecalculateBounds();
        }

        /// <summary>A summary line for the log and the video overlay.</summary>
        public string Status()
        {
            var info = World.Info;
            return $"t {Time_:0.0}s  tiles {info.tile_count}  polys {info.poly_count}  agents {_agents.Count}  trips {TripsReached} reached, {TripsFailed} failed  stall {LongestStall:0.0}s";
        }
    }
}
