// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>
    /// A debug view for one camera that wins over the renderer feature's setting. The Scene view overlay uses it, so a
    /// visualizer can be switched on for a Scene view without editing the renderer asset.
    /// </summary>
    public static class VGDebugOverride
    {
        static readonly Dictionary<Camera, VGDebugView> s_Views = new Dictionary<Camera, VGDebugView>();

        /// <summary>Sets the view for a camera; None removes the override.</summary>
        public static void Set(Camera camera, VGDebugView view)
        {
            if (camera == null) return;
            if (view == VGDebugView.None) s_Views.Remove(camera);
            else s_Views[camera] = view;
        }

        /// <summary>The camera's override, or <paramref name="fallback"/> (the feature's setting) when it has none.</summary>
        public static VGDebugView Get(Camera camera, VGDebugView fallback) =>
            camera != null && s_Views.TryGetValue(camera, out var view) ? view : fallback;

        /// <summary>The camera's override, or None.</summary>
        public static VGDebugView Of(Camera camera) => Get(camera, VGDebugView.None);

        public static void Clear() => s_Views.Clear();
    }
}
