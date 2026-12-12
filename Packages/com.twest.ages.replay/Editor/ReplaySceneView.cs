// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Replay.Editor
{
    /// <summary>Transport and camera controls over the Scene view while playing.</summary>
    [Overlay(typeof(SceneView), "AGES Replay", false)]
    public sealed class ReplayOverlay : Overlay
    {
        public override VisualElement CreatePanelContent()
        {
            var root = new VisualElement();
            root.style.width = 380;
            var hint = new Label("No replay player in Play mode.");
            var bar = new VisualElement();
            var view = new ReplayTimelineView(bar);
            // The runtime sheet places the bar over the game; here it sits in the overlay.
            view.Root.style.position = Position.Relative;
            view.Root.style.left = view.Root.style.right = view.Root.style.bottom = 0;
            foreach (var e in view.Root.Query<VisualElement>().ToList()) e.style.fontSize = 12;
            var camera = new EnumField("Camera", ReplayCameraMode.Follow);
            camera.RegisterValueChangedCallback(e =>
            {
                var spectator = Object.FindAnyObjectByType<ReplaySpectatorCamera>();
                if (spectator != null) spectator.mode = (ReplayCameraMode)e.newValue;
            });
            root.Add(hint);
            root.Add(bar);
            root.Add(camera);
            root.schedule.Execute(() =>
            {
                var player = Application.isPlaying ? Object.FindAnyObjectByType<ReplayPlayer>() : null;
                hint.style.display = player == null ? DisplayStyle.Flex : DisplayStyle.None;
                bar.style.display = camera.style.display = player == null ? DisplayStyle.None : DisplayStyle.Flex;
                if (!ReferenceEquals(view.Backend, player)) view.Backend = player;
                else view.Refresh();
            }).Every(100);
            return root;
        }
    }

    static class ReplayGizmos
    {
        [DrawGizmo(GizmoType.NonSelected | GizmoType.Selected)]
        static void Draw(ReplayProxy proxy, GizmoType type)
        {
            if (!Application.isPlaying || proxy.PlayedBy == null) return;
            var color = (type & GizmoType.Selected) != 0 ? Color.yellow : new Color(0.3f, 0.8f, 1f, 0.9f);
            Handles.color = color;
            var position = proxy.transform.position;
            Handles.DrawWireDisc(position, Vector3.up, 0.5f);
            Handles.Label(position + Vector3.up * 1.6f, $"{proxy.ClassName}  {proxy.Key:x}");

            // The last recorded sample; the gap to the proxy is what interpolation adds.
            if (!proxy.PlayedBy.TryReadValue(proxy.Slot, 0, out var bytes) || bytes.Length != Marshal.SizeOf<AgesTransform>()) return;
            var sample = MemoryMarshal.Read<AgesTransform>(bytes);
            var recorded = new Vector3(sample.pos.x, sample.pos.y, sample.pos.z) + proxy.PlayedBy.worldOffset;
            Handles.color = new Color(color.r, color.g, color.b, 0.4f);
            Handles.DrawWireCube(recorded + Vector3.up * 0.5f, new Vector3(0.4f, 1f, 0.4f));
            Handles.DrawDottedLine(position, recorded, 2f);
        }
    }
}
