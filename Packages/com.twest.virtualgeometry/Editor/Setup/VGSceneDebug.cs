// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;

namespace VirtualGeometry.EditorTools
{
    /// <summary>Switches the virtual geometry debug view per Scene view, without touching the renderer asset.</summary>
    public static class VGSceneDebug
    {
        public static VGDebugView Get(SceneView view) => view == null ? VGDebugView.None : VGDebugOverride.Of(view.camera);

        public static void Set(SceneView view, VGDebugView value)
        {
            if (view == null) return;
            VGDebugOverride.Set(view.camera, value);
            view.Repaint();
        }

        /// <summary>The Scene view the commands act on: the last active one, else the first open one.</summary>
        public static SceneView Target() => SceneView.lastActiveSceneView != null
            ? SceneView.lastActiveSceneView
            : (SceneView.sceneViews.Count > 0 ? (SceneView)SceneView.sceneViews[0] : null);

        /// <summary>Sets every open Scene view (for the VG window's dropdown).</summary>
        public static void SetAll(VGDebugView value)
        {
            foreach (SceneView view in SceneView.sceneViews) Set(view, value);
        }

        static void Menu(VGDebugView value) => Set(Target(), value);

        [MenuItem("Tools/AGES/Virtual Geometry/Debug View/None")] static void None() => Menu(VGDebugView.None);
        [MenuItem("Tools/AGES/Virtual Geometry/Debug View/Clusters")] static void Clusters() => Menu(VGDebugView.Clusters);
        [MenuItem("Tools/AGES/Virtual Geometry/Debug View/Triangles")] static void Triangles() => Menu(VGDebugView.Triangles);
        [MenuItem("Tools/AGES/Virtual Geometry/Debug View/Level Of Detail")] static void Lod() => Menu(VGDebugView.LodLevel);
        [MenuItem("Tools/AGES/Virtual Geometry/Debug View/Raster Path")] static void RasterPath() => Menu(VGDebugView.RasterPath);
        [MenuItem("Tools/AGES/Virtual Geometry/Debug View/Depth")] static void Depth() => Menu(VGDebugView.Depth);
    }

    /// <summary>A Scene view overlay with a dropdown for the virtual geometry debug view of that Scene view.</summary>
    [Overlay(typeof(SceneView), "AGES Virtual Geometry", true)]
    internal sealed class VGSceneDebugOverlay : Overlay
    {
        public override VisualElement CreatePanelContent()
        {
            var view = containerWindow as SceneView;
            var field = new EnumField("Debug view", VGSceneDebug.Get(view))
            {
                tooltip = "Colors this Scene view by clusters, triangles, level of detail, raster path or depth. None draws normally. Only this Scene view changes; the renderer asset is not edited.",
            };
            field.RegisterValueChangedCallback(e => VGSceneDebug.Set(view, (VGDebugView)e.newValue));
            return new VisualElement { style = { minWidth = 220 } }.With(field);
        }
    }

    static class VGVisualElementExtensions
    {
        public static VisualElement With(this VisualElement parent, VisualElement child) { parent.Add(child); return parent; }
    }
}
