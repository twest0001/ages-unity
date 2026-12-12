// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Envq.EditorTools
{
    /// <summary>
    /// Live queries and listeners in Play Mode: the cost of each world's last
    /// frame, running and finished queries, and what every listener knows.
    /// </summary>
    public sealed class QueryDebuggerWindow : AgesWindow
    {
        protected override string SystemName => Envq.Name;
        protected override string SystemPackage => "com.twest.ages.envq";
        protected override string DocsUrl => "Packages/com.twest.ages.envq/Documentation~/index.md";
        protected override int RefreshMs => 200;

        Label _queries, _perception;
        readonly List<AgesPercept> _known = new List<AgesPercept>();

        [MenuItem("Window/AGES/Environment Queries/Query Debugger")]
        [AgesTool("com.twest.ages.envq", "Query Debugger", Description = "Live queries, frame cost and what listeners perceive.")]
        public static void Open() => GetWindow<QueryDebuggerWindow>("Query Debugger");

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView();
            scroll.style.flexGrow = 1;
            var queries = new AgesSection("Queries", "Ages.Envq.Debugger.Queries");
            _queries = new Label { selection = { isSelectable = true } };
            queries.Add(_queries);
            var perception = new AgesSection("Perception", "Ages.Envq.Debugger.Perception");
            _perception = new Label { selection = { isSelectable = true } };
            perception.Add(_perception);
            scroll.Add(queries);
            scroll.Add(perception);
            content.Add(scroll);
        }

        protected override void OnRefresh()
        {
            var q = new StringBuilder();
            foreach (var world in AgesQueryWorld.Live)
            {
                var s = world.Stats;
                q.Append($"{world.name}: {s.milliseconds:0.00} ms ({s.navMilliseconds:0.00} ms NavMesh), {s.slots} slot(s), " +
                         $"{s.rounds} round(s), {s.requests} request(s), {s.navRequests} navigation, {s.sightChecks} sight check(s)\n");
                foreach (var h in world.Running) Describe(q, h);
                foreach (var h in world.Recent) Describe(q, h);
            }
            _queries.text = q.Length == 0 ? "No query world. Enter Play Mode." : q.ToString();

            var p = new StringBuilder();
            foreach (var listener in AgesPerception.All)
            {
                listener.GetKnown(_known);
                p.Append($"{listener.name}: {_known.Count} stimulus(es)\n");
                foreach (var k in _known)
                {
                    var entity = k.Entity;
                    p.Append($"    {(entity != null ? entity.name : k.entityId.ToString())}  {k.sense}  " +
                             $"{(k.sensed ? "sensed" : "lost")}{(k.expired ? ", expired" : "")}  age {k.age:0.0} s  " +
                             $"strength {k.strength:0.##}  at {k.location}\n");
                }
            }
            _perception.text = p.Length == 0 ? "No listeners." : p.ToString();
        }

        static void Describe(StringBuilder text, AgesQueryHandle h)
        {
            text.Append($"    {(h.Query != null ? h.Query.name : "?")}  {h.Status}");
            if (h.IsDone)
                text.Append($"  option {h.OptionIndex}, {h.Results.Count} result(s), best {h.Best.score:0.00}, " +
                            $"{h.Frames} frame(s), {h.HostRequests} request(s)");
            if (h.MissingParams.Count > 0) text.Append("  missing: " + string.Join(", ", h.MissingParams));
            text.Append('\n');
        }
    }
}
