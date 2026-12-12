// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine.UIElements;

namespace Ages.Vfx.Editor
{
    /// <summary>What the world did last frame, and the components feeding it.</summary>
    public sealed class VfxDebuggerWindow : AgesWindow
    {
        protected override string SystemName => VfxSystem.Name;
        protected override string SystemPackage => VfxSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.vfx/Documentation~/index.md";
        protected override int RefreshMs => 200;

        Label _stats, _list;

        [MenuItem("Window/AGES/VFX/Debugger")]
        [AgesTool(VfxSystem.Package, "VFX Debugger", Description = "Batches, particle slots and live effects")]
        static void Open() => GetWindow<VfxDebuggerWindow>("VFX Debugger");

        protected override void BuildContent(VisualElement content)
        {
            _stats = new Label();
            _list = new Label();
            content.Add(_stats);
            content.Add(_list);
        }

        protected override void OnRefresh()
        {
            if (_stats == null) return;
            var s = VfxWorld.LastStats;
            _stats.text = $"instances {s.instance_count}   batches {s.batch_count}   spawn groups {s.group_count}   " +
                          $"particle slots {s.slot_count}   dropped groups {s.dropped_groups}";
            var text = new StringBuilder();
            foreach (var instance in VfxWorld.Instances)
                if (instance != null)
                    text.AppendLine($"{instance.name}: {(instance.effect != null ? instance.effect.name : "no effect")}");
            _list.text = text.ToString();
        }

        protected override string StatusText() => VfxSystem.Error ?? "";
    }
}
