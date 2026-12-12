// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>Opens and closes every lane of one shape, e.g. a crossing behind a traffic light.</summary>
    [AddComponentMenu("AGES/Crowd/Lane Gate")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdComponent.png")]
    public sealed unsafe class LaneGate : MonoBehaviour
    {
        [Tooltip("Crowd world whose lanes this gate opens and closes.")]
        public CrowdWorld world;
        [Tooltip("Lane graph builder that owns the lane shape.")]
        public LaneGraphBuilder builder;
        [Tooltip("Lane shape whose lanes this gate controls.")]
        public LaneShape shape;
        [Tooltip("Whether the lanes are open for agents to walk.")]
        public bool open = true;
        [Tooltip("Seconds between toggles; 0 = no automatic cycle.")] [Min(0)] public float cycle;

        float _time;
        bool _applied = true;
        uint[] _lanes;

        void Update()
        {
            if (world == null || !world.IsCreated) return;
            if (cycle > 0 && (_time += Time.deltaTime) >= cycle) { _time = 0; open = !open; }
            if (open == _applied) return;
            world.SetLanesOpen(Lanes(), open);
            _applied = open;
        }

        uint[] Lanes()
        {
            if (_lanes != null) return _lanes;
            int zone = builder != null && shape != null ? builder.ZoneOf(shape) : -1;
            var system = CrowdSystem.Handle;
            var info = new AgesCrowdGraphInfo { size = (uint)sizeof(AgesCrowdGraphInfo), version = AgesCrowdH.AGES_CROWD_GRAPH_INFO_VERSION };
            AgesCore.Check(system.Api.graph_info(system.Context, world.graph.Id, &info), "graph_info");
            var list = new List<uint>();
            for (uint i = 0; i < info.lane_count; i++)
            {
                AgesCrowdLaneInfo li;
                AgesCore.Check(system.Api.lane_info(system.Context, world.graph.Id, i, &li), "lane_info");
                if (li.zone == zone) list.Add(i);
            }
            return _lanes = list.ToArray();
        }
    }
}
