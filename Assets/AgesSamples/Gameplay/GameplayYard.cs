// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using Ages.Gameplay;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Samples.Yard
{
    /// <summary>
    /// A guard patrols a yard. Every frame a targeting preset picks the enemies
    /// around it (sphere, class filter, distance sort). A condition query decides
    /// when it may recharge, and the recharge is an interaction session that an
    /// approaching enemy aborts. Run by GameplayYardRun; it writes one PNG a frame,
    /// checks the library's answers against its own and exits the editor.
    /// </summary>
    [DefaultExecutionOrder(-100)] // moves the actors before the gameplay world's Update
    public sealed class GameplayYard : MonoBehaviour
    {
        public string outDir;
        public int earlierFailures;

        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 32;
        const float Radius = 6f, GuardSpeed = 4f;
        static readonly Vector3 Station = new Vector3(5f, 1f, 3f);
        static readonly Vector3[] Patrol = { new Vector3(-4, 1, -3), new Vector3(-1, 1, 3), new Vector3(3, 1, -1), new Vector3(-1, 1, -5) };

        sealed class Actor
        {
            public AgesTargetable target;
            public Renderer body;
            public TextMesh label;
            public LineRenderer line;
            public Vector4[] path; // x, z, unused, time
            public string name;
            public bool enemy;
        }

        // Where each enemy is at which second.
        static Vector4 K(float t, float x, float z) => new Vector4(x, z, 0, t);

        static readonly Vector4[][] EnemyPaths =
        {
            new[] { K(0, 17, 6), K(5, 15, 5), K(8.5f, 9, 4), K(11, 4, 4), K(14, 1, 2), K(18, 12, 10), K(26, 15, 11), K(29.5f, 3, 0), K(32, -3, -2) },
            new[] { K(0, -16, 9), K(8, -14, 8), K(11.5f, -3, 4), K(14.5f, 0, -1), K(18, -13, 5), K(27, -14, 4), K(30, -4, 1), K(32, -2, 0) },
            new[] { K(0, 4, -15), K(9, 4, -13), K(12.5f, 4, -3), K(15, 5, -2), K(18, 8, -13), K(25.5f, 6, -13), K(28.5f, 3, -6), K(32, 1, -4) },
        };

        AgesGameplayWorld m_World;
        AgesTargetable m_Guard;
        Renderer m_Pad;
        readonly List<Actor> m_Actors = new List<Actor>();
        TargetingPresetAsset m_Scan;
        ConditionQueryAsset m_MayRecharge;
        InteractionAsset m_Recharge;
        ObjectSlotsAsset m_StationSlots;
        AgesGplayCondState m_Condition;
        AgesGplaySession m_Session;
        bool m_InSession, m_Moving, m_Charging, m_Condit;
        AgesGplayTargetHit[] m_Targets = new AgesGplayTargetHit[0];
        float m_Energy = 55f;
        int m_Frame, m_Patrol;
        readonly List<string> m_Log = new List<string>();
        readonly List<uint> m_Commands = new List<uint>();
        TextMesh m_Hud, m_State;
        Camera m_Camera;
        RenderTexture m_Texture;
        Texture2D m_Image;

        // checks
        int m_Scans, m_ScanWrong, m_OrderWrong, m_ConditionWrong, m_Succeeded, m_Aborted, m_SequenceWrong, m_Errors, m_MaxTargets, m_StunnedSkips;

        bool Stunned(Actor a) => a.name == "Raider C" && Time01 > 13f && Time01 < 25.5f;
        float Time01 => m_Frame / (float)Fps;

        void Start()
        {
            Time.captureDeltaTime = 1f / Fps;
            Directory.CreateDirectory(outDir);
            Application.logMessageReceived += OnLog;
            BuildScene();

            m_World = new GameObject("gameplay world").AddComponent<AgesGameplayWorld>();
            m_World.Command += OnCommand;
            m_World.TargetingComplete += request => { m_Targets = m_World.Results(request); m_World.Release(request); m_Scans++; };

            m_Scan = ScriptableObject.CreateInstance<TargetingPresetAsset>();
            m_Scan.tasks.Add(new AreaSelection { shape = AreaShape.Sphere, radius = Radius, ignoreSource = true });
            m_Scan.tasks.Add(new ClassFilter { required = new[] { "Team.Enemy" }, ignored = new[] { "State.Stunned" } });
            m_Scan.tasks.Add(new DistanceSort());
            m_Scan.Register();

            m_MayRecharge = ScriptableObject.CreateInstance<ConditionQueryAsset>();
            m_MayRecharge.slots.Add(new ContextSlot { name = "energy" });
            m_MayRecharge.slots.Add(new ContextSlot { name = "enemiesNear" });
            m_MayRecharge.conditions.Add(new Condition { slotA = 0, comparison = Comparison.LessOrEqual, intValue = 40 });
            m_MayRecharge.conditions.Add(new Condition { slotA = 1, comparison = Comparison.Equal, intValue = 0 });
            m_Condition = m_World.CreateConditions(m_MayRecharge);
            if (!m_World.Activate(m_Condition)) Debug.LogError("condition activation failed");

            m_Recharge = ScriptableObject.CreateInstance<InteractionAsset>();
            m_Recharge.behaviorId = 1;
            m_Recharge.Register();
            m_StationSlots = ScriptableObject.CreateInstance<ObjectSlotsAsset>();
            m_StationSlots.slots.Add(new ObjectSlot());
            m_StationSlots.Register();
            Note("waiting for the condition");
        }

        // ---- frame -------------------------------------------------------------

        void Update()
        {
            float t = Time01, dt = 1f / Fps;
            foreach (var a in m_Actors)
            {
                if (!a.enemy) continue;
                a.target.tags = Stunned(a) ? new[] { "Team.Enemy", "State.Stunned" } : new[] { "Team.Enemy" };
                if (Stunned(a)) continue;
                var p = a.path;
                int i = 0;
                while (i < p.Length - 2 && t > p[i + 1].w) i++;
                float f = Mathf.Clamp01((t - p[i].w) / (p[i + 1].w - p[i].w));
                var next = new Vector3(Mathf.Lerp(p[i].x, p[i + 1].x, f), 1, Mathf.Lerp(p[i].y, p[i + 1].y, f));
                // Ease back onto the path after a stun.
                a.target.transform.position = Vector3.MoveTowards(a.target.transform.position, next, 9f * dt);
            }

            var guard = m_Guard.transform;
            if (m_Moving)
            {
                Walk(guard, Station, dt);
                if (guard.position == Station)
                {
                    m_Moving = false;
                    m_World.Post(m_Session, AgesGplayH.AGES_GPLAY_SESSION_EVENT_MOVE_SUCCEEDED);
                }
            }
            else if (!m_InSession)
            {
                Walk(guard, Patrol[m_Patrol], dt);
                if (guard.position == Patrol[m_Patrol]) m_Patrol = (m_Patrol + 1) % Patrol.Length;
            }

            if (m_Charging)
            {
                m_Energy = Mathf.Min(100f, m_Energy + 14f * dt);
                if (m_Energy >= 100f)
                {
                    m_Charging = false;
                    m_World.Post(m_Session, AgesGplayH.AGES_GPLAY_SESSION_EVENT_BEHAVIOR_ENDED);
                }
            }
            else m_Energy = Mathf.Max(5f, m_Energy - 5.5f * dt);

            UnityEngine.Physics.SyncTransforms();
            m_World.StartTargeting(m_Scan.Id, m_Guard, guard.rotation, true);
        }

        static void Walk(Transform who, Vector3 to, float dt)
        {
            Vector3 d = to - who.position;
            if (d.sqrMagnitude > 1e-4f) who.rotation = Quaternion.LookRotation(d);
            who.position = Vector3.MoveTowards(who.position, to, GuardSpeed * dt);
        }

        void LateUpdate()
        {
            if (m_Camera == null) return;
            CheckScan();

            int energy = Mathf.RoundToInt(m_Energy), near = m_Targets.Length;
            m_Condit = m_World.Evaluate(m_Condition, AgesGameplayWorld.Value(energy), AgesGameplayWorld.Value(near));
            if (m_Condit != (energy <= 40 && near == 0)) m_ConditionWrong++;

            if (!m_InSession && m_Condit)
            {
                m_Commands.Clear();
                m_Session = m_World.BeginSession(m_Recharge.Id, m_StationSlots.Id, m_Guard.Id, 1000, 1, 0, true);
                m_InSession = true;
                Note("session begins");
            }
            else if (m_InSession && near > 0)
            {
                m_Moving = m_Charging = false;
                Note("enemy near: ABORT");
                m_World.Post(m_Session, AgesGplayH.AGES_GPLAY_SESSION_EVENT_ABORT);
                m_InSession = false; // its last commands arrive next frame
            }

            Draw(energy, near);
            Capture(Path.Combine(outDir, $"frame_{m_Frame:D5}.png"));
            if (++m_Frame >= Fps * Seconds) Finish();
        }

        void OnCommand(AgesGplayCmd cmd)
        {
            m_Commands.Add(cmd.kind);
            if (cmd.kind == AgesGplayH.AGES_GPLAY_CMD_MOVE_TO) { m_Moving = true; Note("-> MOVE_TO station"); }
            else if (cmd.kind == AgesGplayH.AGES_GPLAY_CMD_SOBJ_USE) Note("-> SOBJ_USE (slot in use)");
            else if (cmd.kind == AgesGplayH.AGES_GPLAY_CMD_BEHAVIOR_TRIGGER)
            {
                Note("-> BEHAVIOR_TRIGGER recharge");
                m_Charging = true;
                m_World.Post(cmd.session, AgesGplayH.AGES_GPLAY_SESSION_EVENT_BEHAVIOR_STARTED);
            }
            else if (cmd.kind == AgesGplayH.AGES_GPLAY_CMD_BEHAVIOR_END) Note("-> BEHAVIOR_END" + (cmd.value == 1 ? " (interrupted)" : ""));
            else if (cmd.kind == AgesGplayH.AGES_GPLAY_CMD_SOBJ_RELEASE) Note("-> SOBJ_RELEASE");
            else if (cmd.kind == AgesGplayH.AGES_GPLAY_CMD_SESSION_ENDED)
            {
                bool ok = cmd.value == AgesGplayH.AGES_GPLAY_RESULT_SUCCEEDED;
                Note("-> SESSION_ENDED " + (ok ? "succeeded" : "aborted"));
                CheckSequence(ok);
                if (ok) { m_Succeeded++; m_InSession = false; }
                else m_Aborted++;
                m_World.Release(cmd.session);
            }
        }

        void CheckSequence(bool succeeded)
        {
            var seen = string.Join(",", m_Commands);
            uint move = AgesGplayH.AGES_GPLAY_CMD_MOVE_TO, use = AgesGplayH.AGES_GPLAY_CMD_SOBJ_USE,
                trigger = AgesGplayH.AGES_GPLAY_CMD_BEHAVIOR_TRIGGER, end = AgesGplayH.AGES_GPLAY_CMD_BEHAVIOR_END,
                release = AgesGplayH.AGES_GPLAY_CMD_SOBJ_RELEASE, done = AgesGplayH.AGES_GPLAY_CMD_SESSION_ENDED;
            // An abort while still walking has no behavior to end.
            bool ok = succeeded
                ? seen == string.Join(",", move, use, trigger, release, done)
                : seen == string.Join(",", move, use, trigger, end, release, done) || seen == string.Join(",", move, release, done);
            if (!ok) m_SequenceWrong++;
            Debug.Log($"AGES-INFO gplay-session {(succeeded ? "succeeded" : "aborted")} at {Time01:0.0} s, commands {seen}");
        }

        // The same answer worked out here: enemies whose collider reaches into the
        // sphere and are not stunned, nearest first.
        void CheckScan()
        {
            var expected = new HashSet<ulong>();
            Vector3 from = m_Guard.transform.position;
            foreach (var a in m_Actors)
            {
                if (!a.enemy) continue;
                bool reaches = Vector3.Distance(a.target.GetComponent<Collider>().ClosestPoint(from), from) <= Radius;
                if (reaches && Stunned(a)) m_StunnedSkips++;
                else if (reaches) expected.Add(a.target.Id);
            }
            var got = new HashSet<ulong>();
            float last = 0f;
            foreach (var hit in m_Targets)
            {
                got.Add(hit.entity);
                float d = Vector3.Distance(from, AgesTargetable.Find(hit.entity).transform.position);
                if (d < last - 0.01f) m_OrderWrong++;
                last = d;
            }
            if (!got.SetEquals(expected)) m_ScanWrong++;
            m_MaxTargets = Mathf.Max(m_MaxTargets, m_Targets.Length);
        }

        // ---- picture -----------------------------------------------------------

        void Draw(int energy, int near)
        {
            Vector3 from = m_Guard.transform.position;
            m_Ring.transform.position = new Vector3(from.x, 0.06f, from.z);
            m_Pad.material.color = m_Charging ? new Color(0.2f, 1f, 1f) : m_InSession ? new Color(0.1f, 0.6f, 0.7f) : new Color(0.12f, 0.24f, 0.3f);

            var list = new StringBuilder();
            foreach (var a in m_Actors)
            {
                int rank = -1;
                for (int i = 0; i < m_Targets.Length; i++)
                    if (m_Targets[i].entity == a.target.Id) rank = i;
                var p = a.target.transform.position;
                a.line.enabled = rank >= 0;
                if (rank >= 0)
                {
                    a.line.SetPosition(0, from + Vector3.up * 0.4f);
                    a.line.SetPosition(1, p + Vector3.up * 0.4f);
                    a.line.widthMultiplier = rank == 0 ? 0.22f : 0.06f;
                }
                if (a.enemy)
                {
                    a.body.material.color = Stunned(a) ? new Color(0.45f, 0.3f, 0.55f) : new Color(0.85f, 0.15f, 0.12f);
                }
                a.label.text = rank >= 0 ? $"#{rank + 1} {a.name}" : Stunned(a) ? $"{a.name} (stunned)" : a.name;
                a.label.color = rank == 0 ? Color.yellow : Color.white;
                a.label.transform.position = p + Vector3.up * 1.9f;
                a.label.transform.rotation = m_Camera.transform.rotation;
            }
            for (int i = 0; i < m_Targets.Length; i++)
                foreach (var a in m_Actors)
                    if (a.target.Id == m_Targets[i].entity)
                        list.Append($"\n   {i + 1}.  {a.name}   {Vector3.Distance(from, a.target.transform.position):0.0} m");

            string Yes(bool b) => b ? "<color=#6f6>yes</color>" : "<color=#f66>no</color>";
            m_Hud.text =
                $"<b>TARGETING</b>  sphere {Radius:0} m > only Team.Enemy, not State.Stunned > nearest first{list}\n\n" +
                $"<b>CONDITION</b>  may recharge: {(m_Condit ? "<color=#6f6>TRUE</color>" : "<color=#f66>FALSE</color>")}\n" +
                $"   energy {energy} <= 40:  {Yes(energy <= 40)}\n   enemies near {near} == 0:  {Yes(near == 0)}";
            var log = new StringBuilder("<b>INTERACTION SESSION</b>  commands to the game");
            foreach (var line in m_Log) log.Append("\n   ").Append(line);
            m_State.text = log.ToString();
            m_EnergyBar.localScale = new Vector3(2f * m_Energy / 100f, 0.18f, 0.18f);
            m_EnergyBar.position = from + Vector3.up * 2.1f;
        }

        void Note(string text)
        {
            m_Log.Add($"{Time01,5:0.0}s  {text}");
            if (m_Log.Count > 8) m_Log.RemoveAt(0);
        }

        GameObject m_Ring;
        Transform m_EnergyBar;

        static Material Lit(Color color, string shader = "Universal Render Pipeline/Lit")
        {
            var m = new Material(Shader.Find(shader)) { color = color };
            if (m.HasProperty("_Smoothness")) m.SetFloat("_Smoothness", 0.25f);
            return m;
        }

        Renderer Shape(PrimitiveType type, string name, Vector3 at, Vector3 scale, Color color)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.position = at;
            go.transform.localScale = scale;
            var r = go.GetComponent<Renderer>();
            r.sharedMaterial = Lit(color);
            return r;
        }

        TextMesh Text(string name, float size, TextAnchor anchor)
        {
            var go = new GameObject(name);
            var text = go.AddComponent<TextMesh>();
            var font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            text.font = font;
            go.GetComponent<MeshRenderer>().sharedMaterial = font.material;
            go.GetComponent<MeshRenderer>().shadowCastingMode = ShadowCastingMode.Off;
            text.fontSize = 64;
            text.characterSize = size;
            text.anchor = anchor;
            text.richText = true;
            return text;
        }

        LineRenderer Line(string name, Color color, float width)
        {
            var line = new GameObject(name).AddComponent<LineRenderer>();
            line.sharedMaterial = Lit(color, "Universal Render Pipeline/Unlit");
            line.widthMultiplier = width;
            line.shadowCastingMode = ShadowCastingMode.Off;
            return line;
        }

        Actor Add(string name, string tag, Vector3 at, Color color, bool enemy)
        {
            var body = Shape(PrimitiveType.Capsule, name, at, Vector3.one, color);
            var target = body.gameObject.AddComponent<AgesTargetable>();
            target.tags = new[] { tag };
            var actor = new Actor { name = name, body = body, target = target, enemy = enemy,
                label = Text(name + " label", 0.08f, TextAnchor.LowerCenter), line = Line(name + " line", new Color(1f, 0.8f, 0.1f), 0.1f) };
            m_Actors.Add(actor);
            return actor;
        }

        void BuildScene()
        {
            var sun = new GameObject("sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.3f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(48f, -35f, 0f);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.42f, 0.45f, 0.52f);

            Shape(PrimitiveType.Plane, "ground", Vector3.zero, new Vector3(10, 1, 10), new Color(0.32f, 0.34f, 0.36f));
            var guard = Shape(PrimitiveType.Capsule, "guard", Patrol[0], Vector3.one, new Color(0.1f, 0.4f, 0.95f));
            m_Guard = guard.gameObject.AddComponent<AgesTargetable>();
            m_Guard.tags = new[] { "Team.Ally" };
            var nose = Shape(PrimitiveType.Cube, "nose", Patrol[0] + new Vector3(0, 0.4f, 0.5f), new Vector3(0.3f, 0.2f, 0.35f), Color.white);
            Destroy(nose.GetComponent<Collider>());
            nose.transform.SetParent(guard.transform, true);

            string[] names = { "Raider A", "Raider B", "Raider C" };
            for (int i = 0; i < 3; i++)
                Add(names[i], "Team.Enemy", new Vector3(EnemyPaths[i][0].x, 1, EnemyPaths[i][0].y), new Color(0.85f, 0.15f, 0.12f), true).path = EnemyPaths[i];
            Add("Ally", "Team.Ally", new Vector3(-6, 1, 2), new Color(0.15f, 0.7f, 0.3f), false);
            Add("Crate", "Prop", new Vector3(2, 1, 6), new Color(0.6f, 0.42f, 0.2f), false);
            Add("Barrel", "Prop", new Vector3(-3, 1, -8), new Color(0.6f, 0.42f, 0.2f), false);
            foreach (var at in new[] { new Vector3(-9, 0.75f, -6), new Vector3(10, 0.75f, -4), new Vector3(-8, 0.75f, 8), new Vector3(11, 0.75f, 9) })
                Shape(PrimitiveType.Cube, "block", at, new Vector3(2.4f, 1.5f, 1.6f), new Color(0.5f, 0.52f, 0.56f));

            m_Pad = Shape(PrimitiveType.Cylinder, "station", new Vector3(Station.x, 0.04f, Station.z), new Vector3(2.4f, 0.04f, 2.4f), Color.cyan);
            Destroy(m_Pad.GetComponent<Collider>());
            var post = Shape(PrimitiveType.Cube, "station post", new Vector3(Station.x, 1.1f, Station.z + 1.5f), new Vector3(0.5f, 2.2f, 0.5f), new Color(0.2f, 0.7f, 0.8f));
            var sign = Text("sign", 0.08f, TextAnchor.LowerCenter);
            sign.text = "CHARGING STATION";
            sign.transform.position = post.transform.position + Vector3.up * 1.4f;

            var ring = Line("scan radius", new Color(0.35f, 0.65f, 1f), 0.09f);
            ring.useWorldSpace = false;
            ring.loop = true;
            ring.positionCount = 96;
            for (int i = 0; i < 96; i++)
            {
                float a = i * Mathf.PI * 2f / 96f;
                ring.SetPosition(i, new Vector3(Mathf.Cos(a) * Radius, 0, Mathf.Sin(a) * Radius));
            }
            m_Ring = ring.gameObject;
            m_EnergyBar = Shape(PrimitiveType.Cube, "energy", Vector3.zero, Vector3.one, new Color(0.3f, 1f, 0.3f)).transform;
            Destroy(m_EnergyBar.GetComponent<Collider>());

            m_Camera = new GameObject("camera").AddComponent<Camera>();
            m_Camera.enabled = false;
            m_Camera.fieldOfView = 38f;
            m_Camera.aspect = Width / (float)Height;
            m_Camera.clearFlags = CameraClearFlags.SolidColor;
            m_Camera.backgroundColor = new Color(0.1f, 0.11f, 0.14f);
            m_Camera.transform.position = new Vector3(0, 25, -23);
            m_Camera.transform.LookAt(new Vector3(0, 0, 0.5f));
            sign.transform.rotation = m_Camera.transform.rotation;
            SetAntialiasing(m_Camera);

            // The two text panels, fixed to the camera.
            const float depth = 8f;
            float half = depth * Mathf.Tan(m_Camera.fieldOfView * 0.5f * Mathf.Deg2Rad), wide = half * m_Camera.aspect;
            m_Hud = Panel("targeting panel", new Vector3(-wide + 0.12f, half - 0.12f, depth), TextAnchor.UpperLeft);
            m_State = Panel("session panel", new Vector3(wide - 3.05f, half - 0.12f, depth), TextAnchor.UpperLeft);
            m_Texture = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            m_Image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
        }

        TextMesh Panel(string name, Vector3 local, TextAnchor anchor)
        {
            var text = Text(name, 0.0185f, anchor);
            text.transform.SetParent(m_Camera.transform, false);
            text.transform.localPosition = local;
            return text;
        }

        static void SetAntialiasing(Camera camera)
        {
            var data = UnityEngine.Rendering.Universal.CameraExtensions.GetUniversalAdditionalCameraData(camera);
            data.renderPostProcessing = true;
            data.antialiasing = UnityEngine.Rendering.Universal.AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = UnityEngine.Rendering.Universal.AntialiasingQuality.High;
        }

        void Capture(string path)
        {
            var request = new RenderPipeline.StandardRequest { destination = m_Texture };
            RenderPipeline.SubmitRenderRequest(m_Camera, request);
            var active = RenderTexture.active;
            RenderTexture.active = m_Texture;
            m_Image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = active;
            File.WriteAllBytes(path, m_Image.EncodeToPNG());
        }

        // ---- result ------------------------------------------------------------

        void OnLog(string message, string stack, LogType type)
        {
            // The editor's own indexers can fail on startup; only AGES code is judged.
            bool ours = (message + stack).IndexOf("ages", StringComparison.OrdinalIgnoreCase) >= 0;
            if (ours && (type == LogType.Error || type == LogType.Exception || type == LogType.Assert)) m_Errors++;
        }

        void Finish()
        {
            Application.logMessageReceived -= OnLog;
            int failed = earlierFailures;
            void Report(bool ok, string id, string detail)
            {
                if (!ok) failed++;
                Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} {id} | {detail}");
            }
            Report(m_Scans >= m_Frame - 1 && m_ScanWrong == 0 && m_MaxTargets >= 2 && m_StunnedSkips > 0, "gplay-targeting",
                $"{m_Scans} scans in {m_Frame} frames, {m_ScanWrong} differ from the independent set, up to {m_MaxTargets} targets, {m_StunnedSkips} stunned skips");
            Report(m_OrderWrong == 0, "gplay-sort", $"{m_OrderWrong} out of order");
            Report(m_ConditionWrong == 0, "gplay-condition", $"{m_ConditionWrong} differ; {GameplaySystem.Describe(m_MayRecharge.Id)}");
            Report(m_Succeeded >= 1 && m_Aborted >= 1 && m_SequenceWrong == 0, "gplay-sessions",
                $"{m_Succeeded} succeeded, {m_Aborted} aborted, {m_SequenceWrong} wrong command sequences");
            Report(m_Errors == 0, "gplay-no-errors", $"{m_Errors} errors logged");
            Debug.Log($"AGES-INFO gplay acceptance done, {failed} failed");
#if UNITY_EDITOR
            UnityEditor.EditorApplication.Exit(failed == 0 ? 0 : 1);
#endif
            enabled = false;
        }
    }
}
