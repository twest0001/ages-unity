// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Texgraph.Editor
{
    /// <summary>The last plan and the texture pool.</summary>
    [AgesCapture(520, 320, Name = "texgraph-debugger")]
    public sealed unsafe class TextureGraphDebuggerWindow : AgesWindow
    {
        protected override string SystemName => TextureGraphSystem.Name;
        protected override string SystemPackage => "com.twest.ages.texgraph";
        protected override string DocsUrl => "Packages/com.twest.ages.texgraph/Documentation~/index.md";
        protected override int RefreshMs => 250;

        Label _plan, _pool;

        [AgesTool("com.twest.ages.texgraph", "Texture Graph Debugger", Description = "Last texture graph plan and pool memory")]
        [MenuItem("Window/AGES/Texture Graph/Evaluation Debugger")]
        public static void Open() => GetWindow<TextureGraphDebuggerWindow>();

        void OnEnable() => titleContent = new GUIContent("Texture Graph Debugger");

        protected override void BuildContent(VisualElement content)
        {
            _plan = new Label();
            _pool = new Label();
            content.Add(_plan);
            content.Add(_pool);
            Toolbar.Add(new Button(() => TextureGraphExecutor.Shared.Dispose())
                { text = "Clear Pool", tooltip = "Release every pooled texture; the next plan computes everything again" });
        }

        protected override void OnRefresh()
        {
            var handle = TextureGraphSystem.Handle;
            if (!handle.IsAttached)
            {
                _plan.text = "The library is not loaded: evaluate a graph first.";
                _pool.text = "";
                return;
            }
            var plan = TextureGraphExecutor.Shared.LastPlan;
            _plan.text = plan.serial == 0
                ? "No plan yet."
                : $"Plan {plan.serial}: {plan.pass_count} passes, {plan.nodes_needed} nodes needed, {plan.nodes_reused} cached, " +
                  $"peak {plan.peak_bytes / (1024.0 * 1024.0):0.0} MiB";
            var cache = new AgesTgCacheInfo
                { size = (uint)sizeof(AgesTgCacheInfo), version = AgesTexgraphH.AGES_TG_CACHE_INFO_VERSION };
            if (handle.Api.cache_info(handle.Context, &cache) < 0) return;
            _pool.text = $"Pool: {cache.used_bytes / (1024.0 * 1024.0):0.0} of {cache.budget_bytes / (1024.0 * 1024.0):0} MiB, " +
                         $"{cache.resource_count} textures, {cache.committed_count} with results";
        }
    }
}
