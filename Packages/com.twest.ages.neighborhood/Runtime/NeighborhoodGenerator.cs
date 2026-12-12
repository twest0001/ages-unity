// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Sockets;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>
    /// Builds a neighborhood of streets, lots, houses, fences, trees, power poles and lines from a seed, and places the attach
    /// sockets on everything. Everything is built as children of this object. With AGES World Streaming installed every lot
    /// becomes a streaming unit; with AGES Procedural Graph a yard scatter graph can fill each lot.
    /// </summary>
    [AddComponentMenu("AGES/Neighborhood/Neighborhood Generator")]
    [DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.neighborhood/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.neighborhood/Editor/Icons/NeighborhoodGenerator.png")]
    public sealed class NeighborhoodGenerator : MonoBehaviour
    {
        [Tooltip("Parts and colors. Empty: simple boxes with default colors.")] public HouseKit kit;
        [Tooltip("Streets, lots, houses and power.")] public StreetSettings settings = new StreetSettings();
        [Tooltip("Mark every lot as a World Streaming unit (needs AGES World Streaming).")] public bool streamLots = true;
        [Tooltip("Stream layer that every lot joins (needs AGES World Streaming). Empty: none.")] public ScriptableObject streamLayer;
        [Tooltip("A Procedural Graph that scatters yard detail on each lot (needs AGES Procedural Graph). Empty: none.")] public ScriptableObject yardGraph;
        [Tooltip("Build when the scene starts in play mode, if nothing was built yet.")] public bool generateOnStart;

        /// <summary>The lots built by the last Generate.</summary>
        public readonly List<Lot> lots = new List<Lot>();

        void Start() { if (generateOnStart && Application.isPlaying && transform.childCount == 0) Generate(); }

        /// <summary>Plans the neighborhood without building anything.</summary>
        public NeighborhoodPlan Plan() => StreetLayout.Plan(settings, kit);

        /// <summary>Removes everything built.</summary>
        public void Clear()
        {
            lots.Clear();
            for (int i = transform.childCount - 1; i >= 0; i--)
            {
                var c = transform.GetChild(i).gameObject;
                if (Application.isPlaying) Destroy(c); else DestroyImmediate(c);
            }
        }

        /// <summary>Clears and builds the whole neighborhood. Returns the number of lots.</summary>
        public int Generate()
        {
            Clear();
            HouseSockets.Register();
            var plan = Plan();
            var ctx = new BuildContext(kit);
            var kitUsed = ctx.kit;

            var roads = new GameObject("Roads").transform; roads.SetParent(transform, false);
            foreach (var r in plan.roads)
            {
                ctx.Box(roads, $"Road {r.street + 1}", r.center + new Vector3(0, -0.03f, 0), new Vector3(r.length + 4f, 0.06f, r.width), kitUsed.roadColor);
                float edge = r.width * 0.5f + r.sidewalk * 0.5f;
                ctx.Box(roads, $"Sidewalk {r.street + 1}N", r.center + new Vector3(0, 0.02f, edge), new Vector3(r.length, 0.1f, r.sidewalk), kitUsed.sidewalkColor);
                ctx.Box(roads, $"Sidewalk {r.street + 1}S", r.center + new Vector3(0, 0.02f, -edge), new Vector3(r.length, 0.1f, r.sidewalk), kitUsed.sidewalkColor);
            }

            var lotRoot = new GameObject("Lots").transform; lotRoot.SetParent(transform, false);
            foreach (var p in plan.lots)
            {
                var lot = LotBuilder.Build(p, ctx, lotRoot);
                lots.Add(lot);
                NeighborhoodHooks.LotBuilt?.Invoke(this, lot);
            }

            BuildPower(plan, ctx);
            return lots.Count;
        }

        void BuildPower(NeighborhoodPlan plan, BuildContext ctx)
        {
            var kit = ctx.kit;
            var power = new GameObject("Power").transform; power.SetParent(transform, false);
            var poleObjects = new Dictionary<(int, int), Transform>();
            foreach (var p in plan.poles)
            {
                var pole = new GameObject($"Pole {p.street + 1}.{p.index + 1}").transform;
                pole.SetParent(power, false);
                pole.localPosition = p.position;
                pole.localRotation = Quaternion.Euler(0, p.yaw, 0);
                poleObjects[(p.street, p.index)] = pole;
                float h = kit.poleHeight;
                if (kit.polePrefab != null) ctx.Instance(kit.polePrefab, pole, "Pole", Vector3.zero, Quaternion.identity, Vector3.one);
                else
                {
                    ctx.Primitive(PrimitiveType.Cylinder, pole, "Pole", new Vector3(0, h * 0.5f, 0), new Vector3(0.28f, h * 0.5f, 0.28f), kit.woodColor);
                    ctx.Box(pole, "Cross arm", new Vector3(0, h - 0.4f, 0), new Vector3(0.12f, 0.12f, 2.2f), kit.woodColor, false);
                }
                if (p.transformer)
                {
                    float y = h - 1.7f;
                    if (kit.transformerPrefab != null) ctx.Instance(kit.transformerPrefab, pole, "Transformer", new Vector3(0.45f, y, 0), Quaternion.identity, Vector3.one);
                    else ctx.Primitive(PrimitiveType.Cylinder, pole, "Transformer", new Vector3(0.45f, y, 0), new Vector3(0.55f, 0.35f, 0.55f), new Color(0.45f, 0.47f, 0.5f), false);
                    HouseSockets.Add(pole, "transformer", HouseSockets.Transformer, new Vector3(0.45f, y, 0), Vector3.forward, new Vector2(0.6f, 0.7f), "transformer");
                }
            }

            // Three wires per span, hanging a little between the poles.
            foreach (var p in plan.poles)
            {
                if (!poleObjects.TryGetValue((p.street, p.index + 1), out var next)) continue;
                var a = poleObjects[(p.street, p.index)];
                for (int w = -1; w <= 1; w++)
                {
                    var wire = new GameObject($"Line {p.street + 1}.{p.index + 1}.{w + 2}");
                    wire.transform.SetParent(power, false);
                    var lr = wire.AddComponent<LineRenderer>();
                    lr.useWorldSpace = false;
                    lr.widthMultiplier = 0.035f;
                    lr.sharedMaterial = ctx.Material(new Color(0.08f, 0.08f, 0.08f), 0.3f);
                    lr.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
                    const int n = 10;
                    lr.positionCount = n + 1;
                    var start = a.localPosition + Vector3.up * (kit.poleHeight - 0.4f) + Vector3.forward * 0f + new Vector3(0, 0, w * 0.9f);
                    var end = next.localPosition + Vector3.up * (kit.poleHeight - 0.4f) + new Vector3(0, 0, w * 0.9f);
                    for (int i = 0; i <= n; i++)
                    {
                        float t = i / (float)n;
                        var pt = Vector3.Lerp(start, end, t);
                        pt.y -= 4f * settings.lineSag * t * (1f - t);
                        lr.SetPosition(i, pt);
                    }
                }
            }
        }

        /// <summary>Counts of every socket type under this object.</summary>
        public Dictionary<string, int> CountSockets()
        {
            var counts = new Dictionary<string, int>();
            foreach (var s in GetComponentsInChildren<InteractionSocket>(true))
            {
                counts.TryGetValue(s.socketType, out int n);
                counts[s.socketType] = n + 1;
            }
            return counts;
        }

#if UNITY_EDITOR
        void OnDrawGizmosSelected()
        {
            if (settings == null) return;
            var plan = Plan();
            var old = Gizmos.matrix;
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.color = new Color(0.4f, 0.8f, 1f, 0.8f);
            foreach (var l in plan.lots) Gizmos.DrawWireCube(l.center + Vector3.up * 0.1f, new Vector3(l.width, 0.2f, l.depth));
            Gizmos.color = new Color(0.9f, 0.9f, 0.3f, 0.8f);
            foreach (var r in plan.roads) Gizmos.DrawWireCube(r.center, new Vector3(r.length, 0.2f, r.width));
            Gizmos.color = new Color(0.8f, 0.5f, 0.2f, 0.9f);
            foreach (var p in plan.poles) Gizmos.DrawLine(p.position, p.position + Vector3.up * 8f);
            Gizmos.matrix = old;
        }
#endif
    }
}
