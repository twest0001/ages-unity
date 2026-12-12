// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Wind.Editor
{
    /// <summary>Live state of the wind world: tracks, budget use and the wind at the scene view's pivot.</summary>
    internal sealed class WindDebugWindow : EditorWindow
    {
        Vector2 m_Scroll;

        [MenuItem("Window/AGES/Wind/Wind Debugger")]
        static void Open() => GetWindow<WindDebugWindow>("Wind Debugger");

        void OnInspectorUpdate() => Repaint();

        void OnGUI()
        {
            if (WindSystem.Error != null) EditorGUILayout.HelpBox(WindSystem.Error, MessageType.Error);
            var world = WindWorld.Main;
            if (!world || !world.IsRunning)
            {
                EditorGUILayout.HelpBox("No running Wind World in the open scenes.", MessageType.Info);
                return;
            }
            var info = world.LastInfo;
            EditorGUILayout.LabelField("Library build", WindSystem.Handle.BuildId);
            EditorGUILayout.LabelField("Time", $"{info.time_s:F1} s");
            EditorGUILayout.LabelField("Shared tracks", info.cardinal_count.ToString());
            EditorGUILayout.LabelField("Own tracks", $"{info.promoted_count} ({info.fading_count} fading, {info.dropped_promotions} dropped)");
            EditorGUILayout.LabelField("Bones", info.bone_count.ToString());
            var view = SceneView.lastActiveSceneView;
            if (view && world.Sample(view.pivot, out var wind))
                EditorGUILayout.LabelField("Wind at view pivot", $"{wind.magnitude:F2} m/s  {wind}");

            m_Scroll = EditorGUILayout.BeginScrollView(m_Scroll);
            var tracks = world.Tracks;
            for (int i = 0; tracks.IsCreated && i < info.track_count && i < tracks.Length; i++)
            {
                var t = tracks[i];
                string kind = (t.flags & AgesWindH.AGES_WIND_TRACK_CARDINAL) != 0 ? "shared" :
                    (t.flags & AgesWindH.AGES_WIND_TRACK_FADING) != 0 ? "fading" : "own";
                EditorGUILayout.LabelField($"{i}: {kind}, direction {t.octant}, bones {t.bone_offset}+{t.bone_count}");
            }
            EditorGUILayout.EndScrollView();
        }
    }
}
