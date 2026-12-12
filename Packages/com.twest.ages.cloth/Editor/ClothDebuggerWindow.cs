// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using Ages.EditorKit;
using Unity.Collections;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cloth.EditorTools
{
    /// <summary>SceneView debug lines (every AGES_CLOTH_DEBUG_* bit) and cloth statistics.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a constant table
    public sealed class ClothDebuggerWindow : AgesWindow
    {
        static readonly (uint bit, string name)[] Bits =
        {
            (AgesClothH.AGES_CLOTH_DEBUG_MESH, "Sim mesh"),
            (AgesClothH.AGES_CLOTH_DEBUG_NORMALS, "Normals"),
            (AgesClothH.AGES_CLOTH_DEBUG_MAX_DISTANCE, "Max distance"),
            (AgesClothH.AGES_CLOTH_DEBUG_BACKSTOP, "Backstop"),
            (AgesClothH.AGES_CLOTH_DEBUG_TETHERS, "Tethers"),
            (AgesClothH.AGES_CLOTH_DEBUG_COLLIDERS, "Colliders"),
            (AgesClothH.AGES_CLOTH_DEBUG_CONTACTS, "Contacts"),
            (AgesClothH.AGES_CLOTH_DEBUG_ANIM_DRIVE, "Anim drive"),
            (AgesClothH.AGES_CLOTH_DEBUG_SELF_COLLISION, "Self-collision"),
            (AgesClothH.AGES_CLOTH_DEBUG_REFERENCE, "Reference space"),
        };

        const int Capacity = 65536;

        [SerializeField] uint what = AgesClothH.AGES_CLOTH_DEBUG_COLLIDERS;
        NativeArray<AgesClothDebugLine> _lines;
        StatsPanel _stats;

        [MenuItem("Window/AGES/Cloth/Debugger")]
        [AgesTool(ClothSystem.Package, "Cloth Debugger", Description = "Debug lines and statistics", Order = 4)]
        public static void Open() => GetWindow<ClothDebuggerWindow>("Cloth Debugger");

        protected override string SystemName => ClothSystem.Name;
        protected override string SystemPackage => ClothSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.cloth/Documentation~/index.md";
        protected override int RefreshMs => 250;

        void OnEnable() => SceneView.duringSceneGui += OnScene;

        void OnDisable()
        {
            SceneView.duringSceneGui -= OnScene;
            if (_lines.IsCreated) _lines.Dispose();
        }

        protected override void BuildContent(VisualElement content)
        {
            foreach (var (bit, name) in Bits)
            {
                var toggle = new Toggle(name) { value = (what & bit) != 0 };
                toggle.RegisterValueChangedCallback(e =>
                {
                    what = e.newValue ? what | bit : what & ~bit;
                    SceneView.RepaintAll();
                });
                content.Add(toggle);
            }
            _stats = new StatsPanel();
            content.Add(_stats);
        }

        protected override void OnRefresh()
        {
            if (_stats == null || !ClothSystem.IsOpen) return;
            var s = ClothSystem.Stats();
            _stats.Set("Instances", $"{s.enabled_instances} enabled of {s.instances}");
            _stats.Set("Particles", s.particles.ToString());
            _stats.Set("Asset memory", StatsPanel.Bytes(s.asset_bytes));
            _stats.Set("State memory", StatsPanel.Bytes(s.state_bytes));
            var world = Application.isPlaying ? FindAnyObjectByType<AgesClothWorld>() : null;
            if (!world) return;
            // Contacts and self-collision pairs only exist while they are recorded.
            world.recordDebug = (what & (AgesClothH.AGES_CLOTH_DEBUG_CONTACTS | AgesClothH.AGES_CLOTH_DEBUG_SELF_COLLISION)) != 0;
            _stats.Set("Step + deform (main thread)", $"{world.Scheduler.TickMilliseconds + world.Scheduler.FinishMilliseconds:0.00} ms");
        }

        void OnScene(SceneView view)
        {
            if (what == 0 || Event.current.type != EventType.Repaint) return;
            if (!_lines.IsCreated) _lines = new NativeArray<AgesClothDebugLine>(Capacity, Allocator.Persistent);
            foreach (var cloth in FindObjectsByType<AgesCloth>().Where(c => c.IsSimulating))
            {
                int n = cloth.DebugLines(what, _lines);
                for (int i = 0; i < n; i++)
                {
                    var l = _lines[i];
                    uint c = l.color;
                    Handles.color = new Color32((byte)(c >> 16), (byte)(c >> 8), (byte)c, (byte)(c >> 24));
                    Handles.DrawLine(new Vector3(l.a.x, l.a.y, l.a.z), new Vector3(l.b.x, l.b.y, l.b.z));
                }
            }
        }
    }
}
