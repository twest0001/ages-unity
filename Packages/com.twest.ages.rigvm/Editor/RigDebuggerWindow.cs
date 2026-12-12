// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Rigvm.EditorTools
{
    /// <summary>Which nodes the last evaluation of a running rig visited.</summary>
    [AgesCapture(640, 560, Name = "rigvm-debugger")]
    public sealed unsafe class RigDebuggerWindow : AgesWindow
    {
        [SerializeField] RigGraph target;
        Label _nodes;

        protected override string SystemName => "rigvm";
        protected override string SystemPackage => "com.twest.ages.rigvm";
        protected override string DocsUrl => "docs/systems/rigvm/EDITOR.md";
        protected override int RefreshMs => 200;

        [AgesTool("com.twest.ages.rigvm", "Rig Debugger", Description = "Executed nodes of a running rig.", Order = 61)]
        [MenuItem("Window/AGES/Rig Graph/Rig Debugger")]
        static void Open()
        {
            var window = GetWindow<RigDebuggerWindow>();
            window.titleContent = new GUIContent("Rig Debugger");
            window.BuildInto(window.rootVisualElement);
        }

        protected override void BuildContent(VisualElement content)
        {
            var picker = new ObjectField("Rig") { objectType = typeof(RigGraph), value = target };
            picker.RegisterValueChangedCallback(e => { target = (RigGraph)e.newValue; Refresh(); });
            content.Add(picker);
            var scroll = new ScrollView();
            scroll.style.flexGrow = 1;
            _nodes = new Label();
            scroll.Add(_nodes);
            content.Add(scroll);
        }

        protected override void OnRefresh()
        {
            if (_nodes == null) return;
            if (target == null || !target.IsRunning)
            {
                _nodes.text = "Pick a running rig (enter Play mode).";
                return;
            }
            var library = RigVmLibrary.Handle;
            library.Complete();
            library.Api.set_debug(library.Context, target.Handle, AgesRigvmH.AGES_RIGVM_DEBUG_TRACE);
            var nodes = new AgesRigvmDebugNode[256];
            uint count = 0;
            fixed (AgesRigvmDebugNode* first = nodes)
                library.Api.debug_nodes(library.Context, target.Handle, first, (uint)nodes.Length, &count);
            var text = new StringBuilder();
            for (int i = 0; i < count && i < nodes.Length; i++)
                text.AppendLine($"node {nodes[i].node_id}: {nodes[i].visits} visit(s), order {nodes[i].first_order}");
            _nodes.text = text.ToString();
        }
    }
}
