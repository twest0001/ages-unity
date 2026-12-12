// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine.UIElements;

namespace Ages.Volumetrics.Editor
{
    /// <summary>Live counters of the volume world: streaming, pools and the last frame.</summary>
    public sealed class VolumeDebuggerWindow : AgesWindow
    {
        Label m_Text;

        protected override string SystemName => VolumeSystem.Name;
        protected override string SystemPackage => VolumeSystem.Package;
        protected override int RefreshMs => 250;

        [MenuItem("Window/AGES/Volumetrics/Volume Debugger")]
        public static void Open() => GetWindow<VolumeDebuggerWindow>("Volume Debugger");

        protected override void BuildContent(VisualElement content)
        {
            m_Text = new Label();
            m_Text.style.whiteSpace = WhiteSpace.Normal;
            content.Add(m_Text);
        }

        protected override void OnRefresh()
        {
            if (m_Text == null) return;
            var world = AgesVolumetricsWorld.Existing;
            if (world == null || !world.TryGetStats(out var s))
            {
                m_Text.text = "No volume has been rendered yet. Add the Ages Volumetrics Feature to the URP "
                    + "renderer and a Sparse Volume to the scene.";
                return;
            }
            var o = world.LastOutput;
            var t = new StringBuilder();
            t.AppendLine($"Instances {s.instances}    views {s.views}    assets {s.assets}    pools {s.pools}");
            t.AppendLine($"Resident tiles {s.resident_tiles}    pending {s.pending_requests} "
                + $"({s.pending_bytes / 1048576.0:F1} MiB)    evicted last update {s.evictions_last_update}");
            t.AppendLine($"Page entries {s.page_entries_used}    requested in total "
                + $"{s.bytes_requested_total / 1048576.0:F1} MiB");
            t.AppendLine();
            t.AppendLine($"Last view: {o.instance_count} drawn, {o.culled_count} culled, {o.waiting_count} waiting, "
                + $"{o.light_count} lights, march {o.march_width}x{o.march_height}, "
                + $"{o.cache_update_count} cache updates");
            foreach (var p in world.Pools)
                t.AppendLine($"Atlas {p.atlasA.width}x{p.atlasA.height}x{p.atlasA.volumeDepth} {p.atlasA.graphicsFormat}"
                    + (p.atlasB != null ? $" + {p.atlasB.graphicsFormat}" : ""));
            m_Text.text = t.ToString();
        }
    }
}
