// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Crowd.EditorTools
{
    /// <summary>Live counts of every crowd world, and the agents in the Scene view coloured by level of detail.</summary>
    public sealed class CrowdDebuggerWindow : AgesWindow
    {
        [SerializeField] bool drawInScene = true;
        StatsPanel _stats;

        protected override string SystemName => CrowdSystem.Name;
        protected override string SystemPackage => CrowdSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.crowd/README.md";
        protected override int RefreshMs => 250;

        [MenuItem("Window/AGES/Crowd/Crowd Debugger")]
        [AgesTool("com.twest.ages.crowd", "Crowd Debugger", Description = "Agents, levels of detail and waiting counts of every crowd world")]
        public static CrowdDebuggerWindow Open() => GetWindow<CrowdDebuggerWindow>();

        void OnEnable()
        {
            titleContent = new GUIContent("Crowd");
            SceneView.duringSceneGui += Draw;
        }

        void OnDisable() => SceneView.duringSceneGui -= Draw;

        protected override void BuildContent(VisualElement content)
        {
            var draw = new Toggle("Draw agents in Scene view") { value = drawInScene };
            draw.RegisterValueChangedCallback(e => { drawInScene = e.newValue; SceneView.RepaintAll(); });
            content.Add(draw);
            _stats = new StatsPanel();
            content.Add(_stats);
        }

        protected override void OnRefresh()
        {
            uint agents = 0, waiting = 0, dropped = 0;
            var lod = new uint[AgesCrowdH.AGES_CROWD_LOD_COUNT];
            foreach (var world in CrowdWorld.Live)
            {
                if (!world.IsCreated) continue;
                var s = world.Stats();
                agents += s.agents;
                waiting += s.waiting;
                dropped += s.events_dropped;
                unsafe { for (int i = 0; i < lod.Length; i++) lod[i] += s.lod_count[i]; }
            }
            _stats.Set("Worlds", CrowdWorld.Live.Count.ToString());
            _stats.Set("Agents", agents.ToString());
            _stats.Set("High / Medium / Low / Off", $"{lod[0]} / {lod[1]} / {lod[2]} / {lod[3]}");
            _stats.Set("Waiting", waiting.ToString());
            _stats.Set("Events dropped", dropped.ToString(), dropped > 0 ? AgesStatus.Warn : (AgesStatus?)null);
        }

        void Draw(SceneView view)
        {
            if (!drawInScene || Event.current.type != EventType.Repaint) return;
            var colours = new[] { Color.green, Color.yellow, new Color(1, 0.5f, 0), Color.grey };
            foreach (var world in CrowdWorld.Live)
            {
                if (!world.Poses.IsCreated) continue;
                for (int i = 0; i < world.SlotCount; i++)
                {
                    var info = world.Slots[i];
                    if (info.flags == 0) continue;
                    var p = world.Poses[i].pos;
                    Handles.color = colours[(int)Mathf.Min(info.lod, 3)];
                    Handles.DrawWireDisc(new Vector3(p.x, p.y, p.z), Vector3.up, 0.35f);
                }
            }
        }
    }
}
