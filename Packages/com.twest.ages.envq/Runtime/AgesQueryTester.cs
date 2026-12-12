// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Text;
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>
    /// Runs a query from where this object stands and draws every item it made:
    /// colour by score, crosses for filtered items, the winner ringed. Works in
    /// Edit Mode. It has a private query world, so scene queries are not touched.
    /// </summary>
    [AddComponentMenu("AGES/Environment Queries/Query Tester")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/EnvQuery.png")]
    [ExecuteAlways]
    public sealed class AgesQueryTester : MonoBehaviour
    {
        [Serializable]
        public struct Parameter
        {
            [Tooltip("Run parameter name that the query reads.")]
            public string name;
            [Tooltip("Value the query reads for this parameter.")]
            public float value;
        }

        [Serializable]
        public struct Context
        {
            [Tooltip("Named context asset this entry supplies values for.")]
            public AgesQueryContext context;
            [Tooltip("Transforms that make up the context's locations.")]
            public Transform[] values;
        }

        [Tooltip("Query asset to run from this object.")]
        public AgesEnvQuery query;
        [Tooltip("Whether the run returns the single best item, a random pick from the best, or every matching item.")]
        public EnvqRunMode mode = EnvqRunMode.SingleBest;
        [Tooltip("Values for the run parameters that the query uses.")]
        public List<Parameter> parameters = new List<Parameter>();
        [Tooltip("Values for named contexts. Others come from the context's own provider.")]
        public List<Context> contexts = new List<Context>();
        [Tooltip("Run again whenever something in the scene changes.")] public bool live = true;
        [Tooltip("Show each item's score as text in the Scene view.")]
        public bool drawLabels = true;
        [Tooltip("Size in meters of the item markers in the Scene view.")]
        [Min(0.02f)] public float itemRadius = 0.15f;

        /// <summary>What the last run did.</summary>
        public string Summary { get; private set; } = "Not run yet.";
        public IReadOnlyList<AgesQueryWorld.DebugItem> Items => _items;
        public IReadOnlyList<int> TestIndices => _tests;

        readonly List<AgesQueryWorld.DebugItem> _items = new List<AgesQueryWorld.DebugItem>();
        readonly List<int> _tests = new List<int>();
        readonly List<AgesQueryItem> _winners = new List<AgesQueryItem>();
        AgesQueryWorld _world;
        float _next;
        bool _pending = true;

        void OnEnable() => _pending = true;
        void OnValidate() => _pending = true;

        void OnDisable()
        {
            if (_world == null) return;
            _world.DestroyWorld();
            if (Application.isPlaying) Destroy(_world.gameObject);
            else DestroyImmediate(_world.gameObject);
            _world = null;
        }

        void Update()
        {
            // In Edit Mode Update only runs when the scene changed.
            if (!live && !_pending) return;
            if (Time.realtimeSinceStartup < _next) return;
            _next = Time.realtimeSinceStartup + 0.2f;
            Run();
        }

        public void Run()
        {
            _pending = false;
            _items.Clear();
            _tests.Clear();
            _winners.Clear();
            if (query == null) { Summary = "Assign a query."; return; }
            try
            {
                if (_world == null)
                {
                    var host = new GameObject("Query Tester World") { hideFlags = HideFlags.HideAndDontSave };
                    _world = host.AddComponent<AgesQueryWorld>();
                    _world.stepAutomatically = false;
                    _world.QueriesOnly = true;
                    _world.itemBudget = 0;
                    _world.maxRounds = 64;
                    _world.navRequestsPerFrame = int.MaxValue;
                }
                Physics.SyncTransforms();
                var request = new AgesQueryRequest(query, this, mode) { debug = true, seed = 1 };
                foreach (var p in parameters)
                    if (!string.IsNullOrEmpty(p.name)) request.SetParam(p.name, p.value);
                foreach (var c in contexts)
                {
                    if (c.context == null || c.values == null) continue;
                    foreach (var t in c.values)
                        if (t != null) request.AddContext(c.context, t);
                }
                var handle = _world.RunNow(request);
                _winners.AddRange(handle.Results);
                _world.GetDebugItems(handle, _tests, _items);
                var text = new StringBuilder();
                text.Append($"{handle.Status}: {handle.Results.Count} result(s), {_items.Count} item(s), " +
                            $"{handle.HostRequests} host request(s), {handle.Frames} frame(s).");
                if (handle.Truncated) text.Append("\nItems were cut at the cap.");
                if (handle.MissingParams.Count > 0)
                    text.Append("\nMissing parameters (read as 0): " + string.Join(", ", handle.MissingParams));
                Summary = text.ToString();
                if (handle.IsDone) handle.Release();
                else handle.Abort();
            }
            catch (Exception e)
            {
                Summary = e.Message;
                live = false; // do not repeat the same error every change
                Debug.LogException(e, this);
            }
        }

        void OnDrawGizmos()
        {
            float low = float.MaxValue, high = float.MinValue;
            foreach (var item in _items)
            {
                if (!item.valid) continue;
                low = Mathf.Min(low, item.score);
                high = Mathf.Max(high, item.score);
            }
            foreach (var item in _items)
            {
                if (!item.valid)
                {
                    Gizmos.color = new Color(0.35f, 0.35f, 0.35f, 0.8f);
                    float r = itemRadius * 0.6f;
                    Gizmos.DrawLine(item.position + new Vector3(-r, 0, -r), item.position + new Vector3(r, 0, r));
                    Gizmos.DrawLine(item.position + new Vector3(-r, 0, r), item.position + new Vector3(r, 0, -r));
                    continue;
                }
                float k = high > low ? (item.score - low) / (high - low) : 1f;
                Gizmos.color = Color.Lerp(new Color(0.9f, 0.2f, 0.15f), new Color(0.2f, 0.85f, 0.25f), k);
                Gizmos.DrawSphere(item.position, itemRadius);
#if UNITY_EDITOR
                if (drawLabels) UnityEditor.Handles.Label(item.position + Vector3.up * (itemRadius * 2f), item.score.ToString("0.00"));
#endif
            }
            Gizmos.color = Color.white;
            foreach (var w in _winners)
            {
                Gizmos.DrawWireSphere(w.position, itemRadius * 2f);
                Gizmos.DrawLine(transform.position, w.position);
                if (mode != EnvqRunMode.AllMatching) break;
            }
        }
    }
}
