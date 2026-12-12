// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Envq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Samples.EnvQueries
{
    /// <summary>
    /// The sample scene and its acceptance run:
    ///   -executeMethod Ages.Samples.EnvQueries.EnvQueryChecks.Run   (batch mode, no -quit)
    /// Needs the envq library installed. Logs AGES-PASS and AGES-FAIL lines and
    /// exits with 1 if anything failed. Everything runs in Edit Mode, stepping the
    /// query world by hand.
    /// </summary>
    public static class EnvQueryChecks
    {
        const float Dt = 1f / 60f;
        static int s_Failed;

        [MenuItem("Window/AGES/Environment Queries/Create Sample Scene")]
        public static void CreateScene()
        {
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects);
            var rig = Build(out var world, out var querier, out var threat);
            var agent = querier.gameObject.AddComponent<SampleAgent>();
            agent.world = world;
            agent.threat = threat.transform;
            var camera = Camera.main;
            if (camera != null) camera.transform.SetPositionAndRotation(new Vector3(0, 30, -24), Quaternion.Euler(52, 0, 0));
            EditorSceneManager.SaveScene(scene, "Assets/AgesSamples/EnvQuery/EnvQuerySample.unity");
            Selection.activeGameObject = rig;
        }

        public static void Run()
        {
            int failed = RunAll();
            if (Application.isBatchMode) EditorApplication.Exit(failed == 0 ? 0 : 1);
        }

        /// <summary>Every scenario; returns the number that failed.</summary>
        public static int RunAll()
        {
            s_Failed = 0;
            Application.SetStackTraceLogType(LogType.Log, StackTraceLogType.None);
            Section("cover", Cover);
            Section("flee", Flee);
            Section("guard", Guard);
            Section("team", Team);
            Section("hotswap", HotSwapMidQuery);
            // The default cap on NavMesh requests answers about one projected query a
            // frame: reported, not judged. The judged run raises it.
            Section("crowd-default", () => Crowd(0, false));
            Section("crowd", () => Crowd(2048, true));
            Audit();
            Debug.Log($"AGES-INFO envq checks done, {s_Failed} failed");
            return s_Failed;
        }

        static void Report(bool ok, string name, string detail)
        {
            if (!ok) s_Failed++;
            Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} envq-{name} | {detail}");
        }

        static void Section(string name, Action body)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            try { body(); }
            catch (Exception e) { Report(false, name, "exception: " + e); }
            finally
            {
                // Edit Mode runs no OnDisable for the world: free it by hand.
                foreach (var w in new List<AgesQueryWorld>(AgesQueryWorld.Live)) w.DestroyWorld();
                AgesHost.DrainLog();
            }
        }

        // The editor kit's package check (docs/EDITOR-UX.md section 12).
        static void Audit()
        {
            var errors = new List<string>();
            foreach (var issue in Ages.EditorKit.AgesEditorAudit.Run("com.twest.ages.envq"))
                if (issue.Severity == Ages.EditorKit.AgesSeverity.Error) errors.Add(issue.Message);
            Report(errors.Count == 0, "editor.audit", errors.Count == 0 ? "no errors" : string.Join(" / ", errors));
        }

        // 200 agents asking for cover every half second: the cost to report.
        static void Crowd(int navCap, bool judge)
        {
            Build(out var world, out var querier, out var threat);
            if (navCap > 0) world.navRequestsPerFrame = navCap;
            var context = SampleQueries.Context("Threat");
            var query = SampleQueries.Cover(context);
            var agents = new List<AgesQueryEntity>();
            for (int i = 0; i < 200; i++)
                agents.Add(Agent(querier.transform.parent, "Crowd " + i, new Vector3(i % 20 - 10f, 0, i / 20 - 16f), 1));
            Physics.SyncTransforms();
            world.Step(Dt); // registers the entities

            const int frames = 240, period = 30;
            int started = 0, finished = 0, succeeded = 0, rounds = 0, requests = 0;
            double total = 0, nav = 0, worst = 0;
            for (int f = 0; f < frames; f++)
            {
                for (int i = f % period; i < agents.Count; i += period)
                {
                    var request = new AgesQueryRequest(query, agents[i]).AddContext(context, threat.transform);
                    world.Run(request, done =>
                    {
                        finished++;
                        if (done.Succeeded) succeeded++;
                    });
                    started++;
                }
                world.Step(Dt);
                total += world.Stats.milliseconds;
                nav += world.Stats.navMilliseconds;
                worst = Math.Max(worst, world.Stats.milliseconds);
                rounds += world.Stats.rounds;
                requests += world.Stats.requests;
            }
            // The step time does not include Run(), which is the caller's cost.
            string detail =
                $"200 agents, {world.navRequestsPerFrame} NavMesh requests a frame: {total / frames:0.00} ms a frame (worst {worst:0.00}), NavMesh {(total > 0 ? 100 * nav / total : 0):0}%, " +
                $"{(float)rounds / frames:0.0} rounds and {requests / frames} requests a frame, {finished}/{started} queries finished";
            if (judge) Report(finished > started / 2 && succeeded > 0, "crowd", detail);
            else Debug.Log("AGES-INFO envq-crowd-default | " + detail);
        }

        // ---- scene -----------------------------------------------------------

        static GameObject Build(out AgesQueryWorld world, out AgesQueryEntity querier, out AgesQueryEntity threat)
        {
            var root = new GameObject("Env Query Sample");
            var arena = new GameObject("Arena").AddComponent<SampleArena>();
            arena.transform.SetParent(root.transform, false);
            arena.Populate();
            arena.Build();
            world = new GameObject("Query World").AddComponent<AgesQueryWorld>();
            world.transform.SetParent(root.transform, false);
            querier = Agent(root.transform, "Querier", new Vector3(0, 0, 0), 1);
            threat = Agent(root.transform, "Threat", new Vector3(0, 0, 14), 2);
            Physics.SyncTransforms();
            return root;
        }

        static AgesQueryEntity Agent(Transform parent, string name, Vector3 at, int team)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            go.name = name;
            go.transform.SetParent(parent, false);
            go.transform.position = at + Vector3.up;
            // The transform is the capsule's middle: sight aims a little above it.
            var e = go.AddComponent<AgesQueryEntity>();
            e.team = team;
            e.sightOffset = new Vector3(0, 0.5f, 0);
            e.RefreshColliders();
            return e;
        }

        static AgesQueryHandle Finish(AgesQueryWorld world, AgesQueryHandle handle, int frames = 600)
        {
            for (int i = 0; i < frames && !handle.IsDone; i++) world.Step(Dt);
            return handle;
        }

        // Bodies do not count as cover: the line starts inside or behind them.
        internal static bool Blocked(Vector3 from, Vector3 to)
        {
            foreach (var hit in Physics.RaycastAll(from, (to - from).normalized, Vector3.Distance(from, to)))
                if (hit.collider.GetComponentInParent<AgesQueryEntity>() == null) return true;
            return false;
        }

        // ---- scenarios --------------------------------------------------------

        static void Cover()
        {
            Build(out var world, out var querier, out var threat);
            var context = SampleQueries.Context("Threat");
            var request = new AgesQueryRequest(SampleQueries.Cover(context), querier).AddContext(context, threat.transform);
            var h = Finish(world, world.Run(request));
            bool hidden = h.Succeeded && Blocked(h.Best.position + Vector3.up, threat.transform.position + Vector3.up * 1.5f);
            Report(hidden, "cover", $"{h.Status}, best {h.Best.position}, hidden {hidden}, {h.HostRequests} requests, {h.Frames} frames, " +
                                    $"{world.Stats.milliseconds:0.00} ms last step");
        }

        static void Flee()
        {
            Build(out var world, out var querier, out var threat);
            var context = SampleQueries.Context("Threat");
            var request = new AgesQueryRequest(SampleQueries.Flee(context), querier).AddContext(context, threat.transform);
            var h = Finish(world, world.Run(request));
            float before = Vector3.Distance(querier.transform.position, threat.transform.position);
            float after = h.Succeeded ? Vector3.Distance(h.Best.position, threat.transform.position) : 0f;
            Report(h.Succeeded && after > before + 4f, "flee", $"{h.Status}, {before:0.0} m -> {after:0.0} m from the threat, {h.Frames} frames");
        }

        static AgesPerception Listener(AgesQueryEntity body, AgesSenseSettings settings)
        {
            var p = body.gameObject.AddComponent<AgesPerception>();
            p.settings = settings;
            p.eyeHeight = 0.5f;
            return p;
        }

        static void Guard()
        {
            Build(out var world, out var guard, out var intruder);
            // Behind the guard and behind a wall: only hearing can find it.
            intruder.transform.position = new Vector3(-2, 1, -11);
            Physics.SyncTransforms();
            var p = Listener(guard, SampleQueries.Senses(1f, true));
            var heard = new List<AgesPercept>();
            int forgotten = 0;
            p.PerceptionUpdated += e => { if (e.sense == AgesSense.Hearing && e.sensed) heard.Add(e); };
            p.Forgotten += _ => forgotten++;
            world.Step(Dt);
            AgesPerceptionEvents.ReportNoise(intruder.transform.position, intruder, 1f, 0f, "Step");
            for (int i = 0; i < 5; i++) world.Step(Dt);
            bool ok = heard.Count > 0 && heard[0].entityId == intruder.Id;
            for (int i = 0; i < 180; i++) world.Step(Dt);
            Report(ok && forgotten > 0, "guard", $"heard {heard.Count}, forgotten {forgotten} after max age");
        }

        static void Team()
        {
            Build(out var world, out var guard, out var intruder);
            intruder.transform.position = new Vector3(10, 1, 12);
            guard.transform.position = new Vector3(10, 1, 6);
            var mate = Agent(guard.transform.parent, "Team Mate", new Vector3(-12, 0, -12), 1);
            // The mate looks away from everything.
            mate.transform.rotation = Quaternion.Euler(0, 225, 0);
            Physics.SyncTransforms();
            var seer = Listener(guard, SampleQueries.Senses(5f, false));
            var other = Listener(mate, SampleQueries.Senses(5f, false));
            bool saw = false, told = false;
            seer.PerceptionUpdated += e =>
            {
                if (saw || e.sense != AgesSense.Sight || !e.sensed || e.entityId != intruder.Id) return;
                saw = true;
                AgesPerceptionEvents.ReportTeam(guard.team, intruder, e.location, guard.transform.position, 100f);
            };
            other.PerceptionUpdated += e => told |= e.sense == AgesSense.Team && e.entityId == intruder.Id;
            for (int i = 0; i < 60; i++) world.Step(Dt);
            Report(saw && told, "team", $"guard saw {saw}, team mate told {told}");
        }

        static void HotSwapMidQuery()
        {
            Build(out var world, out var querier, out var threat);
            // A small budget, so that the query spans several frames.
            world.itemBudget = 16;
            var context = SampleQueries.Context("Threat");
            var query = SampleQueries.Flee(context);
            AgesQueryRequest Request() => new AgesQueryRequest(query, querier) { seed = 7 }.AddContext(context, threat.transform);
            var reference = Finish(world, world.Run(Request()));
            var swapped = world.Run(Request());
            world.Step(Dt);
            bool midway = !swapped.IsDone;
            var record = HotSwap.Swap(Ages.Envq.Envq.Name);
            Finish(world, swapped);
            bool same = reference.Succeeded && swapped.Succeeded &&
                        Vector3.Distance(reference.Best.position, swapped.Best.position) < 1e-3f;
            Report(record != null && record.Succeeded && midway && same, "hotswap",
                $"swap {(record == null ? "none" : record.Succeeded ? "ok" : "failed")}, mid-query {midway}, same result {same}");
        }
    }
}
