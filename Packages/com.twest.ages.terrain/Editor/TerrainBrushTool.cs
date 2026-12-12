// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.EditorTools;
using UnityEngine;

namespace Ages.Terrain.Editor
{
    /// <summary>
    /// Scene view brush for the selected AGES terrain. Shift inverts raise, paint
    /// and hole. A finished stroke is written back to the terrain asset. No undo yet.
    /// </summary>
    [EditorTool("AGES Terrain Brush", typeof(AgesTerrainComponent))]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed class TerrainBrushTool : EditorTool
    {
        static readonly string[] s_Names = { "Raise", "Smooth", "Flatten", "Noise", "Paint", "Hole" };
        static int s_Mode;
        static float s_Radius = 8f, s_Strength = 0.25f, s_Falloff = 0.5f, s_NoiseScale = 8f;
        static int s_Layer;

        bool _stroke;
        float _flattenHeight;

        public override void OnToolGUI(EditorWindow window)
        {
            var terrain = target as AgesTerrainComponent;
            if (terrain == null || !terrain.IsCreated || terrain.Asset == null) return;
            DrawPanel(terrain);

            var e = Event.current;
            if (e.alt) return; // camera orbit
            int control = GUIUtility.GetControlID(FocusType.Passive);
            if (e.type == EventType.Layout) HandleUtility.AddDefaultControl(control);

            var ray = HandleUtility.GUIPointToWorldRay(e.mousePosition);
            bool over = terrain.Raycast(ray, 100000f, out var hit);
            if (over)
            {
                var point = AgesTerrainComponent.FromNative(hit.position);
                Handles.color = Color.white;
                Handles.DrawWireDisc(point, Vector3.up, s_Radius);
                Handles.DrawWireDisc(point, Vector3.up, s_Radius * (1f - s_Falloff));

                if (e.button == 0 && e.type == EventType.MouseDown)
                {
                    _stroke = true;
                    _flattenHeight = point.y - terrain.transform.position.y;
                    GUIUtility.hotControl = control;
                }
                if (_stroke && e.button == 0 && (e.type == EventType.MouseDown || e.type == EventType.MouseDrag))
                {
                    Stamp(terrain, point, e.shift);
                    e.Use();
                }
            }
            if (_stroke && e.type == EventType.MouseUp && e.button == 0)
            {
                _stroke = false;
                GUIUtility.hotControl = 0;
                Store(terrain);
                e.Use();
            }
            if (e.type == EventType.MouseMove) window.Repaint();
        }

        static void DrawPanel(AgesTerrainComponent terrain)
        {
            Handles.BeginGUI();
            using (new GUILayout.AreaScope(new Rect(10, 10, 260, 150), GUIContent.none, EditorStyles.helpBox))
            {
                s_Mode = GUILayout.SelectionGrid(s_Mode, s_Names, 3);
                s_Radius = EditorGUILayout.Slider("Radius", s_Radius, 0.5f, 200f);
                s_Strength = EditorGUILayout.Slider("Strength", s_Strength, 0.01f, 1f);
                s_Falloff = EditorGUILayout.Slider("Falloff", s_Falloff, 0f, 1f);
                if (s_Mode == 3) s_NoiseScale = EditorGUILayout.Slider("Noise scale", s_NoiseScale, 0.5f, 100f);
                if (s_Mode == 4)
                    s_Layer = EditorGUILayout.IntSlider("Layer", s_Layer, 0, Mathf.Max(0, terrain.Asset.LayerCount - 1));
            }
            Handles.EndGUI();
        }

        void Stamp(AgesTerrainComponent terrain, Vector3 point, bool invert)
        {
            var brush = new AgesTerrainBrush
            {
                center = AgesTerrainComponent.ToNative(point),
                radius = s_Radius,
                falloff = s_Falloff,
                strength = s_Strength,
            };
            switch (s_Mode)
            {
                case 0:
                    brush.op = AgesTerrainH.AGES_TERRAIN_BRUSH_RAISE;
                    if (invert) brush.strength = -s_Strength;
                    break;
                case 1:
                    brush.op = AgesTerrainH.AGES_TERRAIN_BRUSH_SMOOTH;
                    break;
                case 2:
                    brush.op = AgesTerrainH.AGES_TERRAIN_BRUSH_FLATTEN;
                    brush.target_height = _flattenHeight;
                    break;
                case 3:
                    brush.op = AgesTerrainH.AGES_TERRAIN_BRUSH_NOISE;
                    brush.noise_scale = s_NoiseScale;
                    break;
                case 4:
                    if (terrain.Asset.LayerCount == 0) return;
                    brush.op = invert ? AgesTerrainH.AGES_TERRAIN_BRUSH_ERASE : AgesTerrainH.AGES_TERRAIN_BRUSH_PAINT;
                    brush.layer = (uint)s_Layer;
                    break;
                default:
                    brush.op = invert ? AgesTerrainH.AGES_TERRAIN_BRUSH_FILL : AgesTerrainH.AGES_TERRAIN_BRUSH_HOLE;
                    break;
            }
            terrain.Apply(brush);
        }

        // Copy the edited planes into the asset so they are still there next load.
        static void Store(AgesTerrainComponent terrain)
        {
            var asset = terrain.Asset;
            var all = new AgesTerrainRect { width = (uint)asset.GridX, height = (uint)asset.GridY };
            int samples = asset.GridX * asset.GridY;

            var bytes = terrain.ReadRegion(AgesTerrainH.AGES_TERRAIN_REGION_HEIGHTS, 0, all);
            var heights = new ushort[samples];
            System.Buffer.BlockCopy(bytes, 0, heights, 0, bytes.Length);

            byte[] weights = null;
            if (asset.LayerCount > 0)
            {
                weights = new byte[samples * asset.LayerCount];
                for (int l = 0; l < asset.LayerCount; l++)
                    terrain.ReadRegion(AgesTerrainH.AGES_TERRAIN_REGION_WEIGHTS, (uint)l, all).CopyTo(weights, l * samples);
            }
            var visibility = terrain.ReadRegion(AgesTerrainH.AGES_TERRAIN_REGION_VISIBILITY, 0, all);
            asset.SetData(heights, weights, visibility);
            EditorUtility.SetDirty(asset);
        }
    }
}
