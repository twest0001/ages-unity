// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Texgraph.Editor
{
    /// <summary>Every output of one graph, re-evaluated when asked.</summary>
    [AgesCapture(720, 560, Name = "texgraph-preview")]
    public sealed unsafe class TextureGraphPreviewWindow : AgesWindow
    {
        protected override string SystemName => TextureGraphSystem.Name;
        protected override string SystemPackage => "com.twest.ages.texgraph";
        protected override string DocsUrl => "Packages/com.twest.ages.texgraph/Documentation~/kernels.md";

        [SerializeField] TextureGraphAsset _asset;
        readonly List<RenderTexture> _textures = new List<RenderTexture>();
        VisualElement _grid;
        Label _message;

        [AgesTool("com.twest.ages.texgraph", "Texture Graph Preview", Description = "Outputs of a texture graph")]
        [MenuItem("Window/AGES/Texture Graph/Preview")]
        public static void Open() => GetWindow<TextureGraphPreviewWindow>();

        void OnEnable() => titleContent = new GUIContent("Texture Graph Preview");

        void OnDisable() => ReleaseTextures();

        protected override void BuildContent(VisualElement content)
        {
            var field = new ObjectField("Graph") { objectType = typeof(TextureGraphAsset), value = _asset };
            field.RegisterValueChangedCallback(e =>
            {
                _asset = (TextureGraphAsset)e.newValue;
                Evaluate();
            });
            content.Add(field);
            Toolbar.Add(new Button(Evaluate) { text = "Evaluate" });
            _message = new Label("Pick a texture graph.");
            content.Add(_message);
            var scroll = new ScrollView { style = { flexGrow = 1 } };
            _grid = new VisualElement { style = { flexDirection = FlexDirection.Row, flexWrap = Wrap.Wrap } };
            scroll.Add(_grid);
            content.Add(scroll);
            Evaluate();
        }

        void Evaluate()
        {
            if (_grid == null) return;
            ReleaseTextures();
            _grid.Clear();
            if (_asset == null)
            {
                _message.text = "Pick a texture graph.";
                return;
            }
            var handle = TextureGraphSystem.Open();
            ref var api = ref handle.Api;
            ulong graphId = unchecked((ulong)(uint)_asset.GetHashCode()) | (1UL << 62);
            AgesTgInstance instance = default;
            try
            {
                TextureGraphEditorKernels.Collect(_asset);
                var executor = TextureGraphExecutor.Shared;
                var images = new Dictionary<ulong, Texture>();
                var blob = _asset.Compile(TextureGraphCatalogue.Load(), images, executor.Materials);
                foreach (var pair in images)
                {
                    executor.Images[pair.Key] = pair.Value;
                    var desc = new AgesTgImageDesc
                    {
                        size = (uint)sizeof(AgesTgImageDesc), version = AgesTexgraphH.AGES_TG_IMAGE_DESC_VERSION,
                        width = (uint)pair.Value.width, height = (uint)pair.Value.height,
                        format = AgesTexgraphH.AGES_TG_FORMAT_RGBA8, content_version = pair.Value.updateCount,
                    };
                    TextureGraphSystem.Check(api.image_register(handle.Context, pair.Key, &desc), "texgraph image_register");
                }
                fixed (byte* p = blob)
                    TextureGraphSystem.Check(api.graph_register(handle.Context, graphId,
                        new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 }), "texgraph graph_register");
                var instanceDesc = new AgesTgInstanceDesc
                {
                    size = (uint)sizeof(AgesTgInstanceDesc), version = AgesTexgraphH.AGES_TG_INSTANCE_DESC_VERSION, graph_id = graphId,
                };
                TextureGraphSystem.Check(api.instance_create(handle.Context, &instanceDesc, &instance), "texgraph instance_create");
                if (!executor.Begin(instance, ShowResults, maxLog2: 10))
                {
                    _message.text = "Another texture graph is being evaluated.";
                    return;
                }
                executor.Step();
            }
            catch (System.Exception e)
            {
                _message.text = e.Message;
                Debug.LogException(e);
            }
            finally
            {
                if (instance.id != 0) handle.Api.instance_destroy(handle.Context, instance);
                handle.Api.graph_unregister(handle.Context, graphId);
            }
        }

        void ShowResults(List<TextureGraphResult> results)
        {
            _message.text = $"{results.Count} output(s), at most 1024 px.";
            foreach (var r in results)
            {
                _textures.Add(r.Texture);
                var cell = new VisualElement { style = { width = 270, marginRight = 6, marginBottom = 6 } };
                string name = r.OutputIndex >= 0 && r.OutputIndex < _asset.outputs.Count ? _asset.outputs[r.OutputIndex].name : "Preview";
                cell.Add(new Label($"{name}  {r.Texture.width} x {r.Texture.height}"));
                cell.Add(new Image { image = r.Texture, scaleMode = ScaleMode.ScaleToFit, style = { width = 256, height = 256 } });
                _grid.Add(cell);
            }
        }

        void ReleaseTextures()
        {
            foreach (var rt in _textures)
            {
                if (rt == null) continue;
                rt.Release();
                DestroyImmediate(rt);
            }
            _textures.Clear();
        }
    }
}
