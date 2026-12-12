// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Texgraph
{
    /// <summary>Evaluates a texture graph at run time and applies its outputs to a renderer.</summary>
    [ExecuteAlways, AddComponentMenu("AGES/Texture Graph/Texture Graph")]
    [UnityEngine.Icon("Packages/com.twest.ages.texgraph/Editor/Icons/AgesTexgraphComponent.png")]
    public sealed unsafe class AgesTextureGraph : MonoBehaviour
    {
        [Serializable]
        public struct Target
        {
            [Tooltip("graph output name")]
            public string output;      // graph output name
            [Tooltip("material texture property, e.g. _BaseMap")]
            public string property;    // material texture property, e.g. _BaseMap
        }

        [Serializable]
        public struct Override
        {
            [Tooltip("a parameter of the graph")]
            public string parameter;   // a parameter of the graph
            [Tooltip("INT, BOOL and ENUM parameters use x")]
            public Vector4 value;      // INT, BOOL and ENUM parameters use x
        }

        [Tooltip("Texture graph this component evaluates.")]
        public TextureGraphAsset graph;
        [Tooltip("Parameter values that replace the graph's defaults for this object.")]
        public List<Override> overrides = new List<Override>();
        [Tooltip("Renderer whose material receives the graph outputs.")]
        public Renderer targetRenderer;
        public List<Target> targets = new List<Target> { new Target { output = "BaseColor", property = "_BaseMap" } };
        [Tooltip("Random seed; the same seed gives the same textures.")]
        public uint seed;
        [Min(1)] public int passesPerFrame = 64;

        readonly Dictionary<uint, RenderTexture> _results = new Dictionary<uint, RenderTexture>();
        AgesTgInstance _instance;
        ulong _graphId;
        uint _generation;
        bool _dirty, _running, _overridesChanged;
        MaterialPropertyBlock _block;

        public RenderTexture Output(string name) => _results.TryGetValue(AgesCore.NameId(name), out var rt) ? rt : null;

        void OnEnable() => Rebuild();

        void OnDisable() => Teardown();

        /// <summary>Recompiles the asset and re-evaluates.</summary>
        public void Rebuild()
        {
            Teardown();
            if (graph == null) return;
            var handle = TextureGraphSystem.Open();
            ref var api = ref handle.Api;
            var executor = TextureGraphExecutor.Shared;
            foreach (var kernel in graph.kernels)
                if (kernel != null) TextureGraphExecutor.RegisteredKernels[kernel.name] = kernel;
            var images = new Dictionary<ulong, Texture>();
            var blob = graph.Compile(TextureGraphCatalogue.Load(), images, executor.Materials);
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
            _graphId = unchecked((ulong)GetHashCode()) + 1UL;
            fixed (byte* p = blob)
            {
                var view = new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 };
                TextureGraphSystem.Check(api.graph_register(handle.Context, _graphId, view), "texgraph graph_register");
            }
            var instanceDesc = new AgesTgInstanceDesc
            {
                size = (uint)sizeof(AgesTgInstanceDesc), version = AgesTexgraphH.AGES_TG_INSTANCE_DESC_VERSION,
                graph_id = _graphId, seed = seed,
            };
            AgesTgInstance instance;
            TextureGraphSystem.Check(api.instance_create(handle.Context, &instanceDesc, &instance), "texgraph instance_create");
            _instance = instance;
            _generation = handle.Generation;
            _overridesChanged = true;
            _dirty = true;
        }

        /// <summary>Overrides a graph parameter. Kept on the component, so it survives a rebuild.</summary>
        public void SetParameter(string name, Vector4 value)
        {
            var entry = new Override { parameter = name, value = value };
            int at = overrides.FindIndex(o => o.parameter == name);
            if (at < 0) overrides.Add(entry); else overrides[at] = entry;
            _overridesChanged = true;
        }

        void OnValidate() => _overridesChanged = true;

        // An override removed from the list keeps its last value until the next Rebuild.
        void ApplyOverrides()
        {
            _overridesChanged = false;
            if (graph == null) return;
            foreach (var o in overrides)
            {
                var parameter = graph.parameters.Find(p => p.name == o.parameter);
                if (parameter != null) Send(o.parameter, o.value, parameter.type);
            }
        }

        void Send(string name, Vector4 value, int type)
        {
            var handle = TextureGraphSystem.Handle;
            var v = new AgesTgParamValue { name_id = AgesCore.NameId(name), type = type };
            v.value[0] = value.x; v.value[1] = value.y; v.value[2] = value.z; v.value[3] = value.w;
            TextureGraphSystem.Check(handle.Api.instance_set_params(handle.Context, _instance, &v, 1), "texgraph set_params");
            _dirty = true;
        }

        void Update()
        {
            if (_instance.id == 0) return;
            // A hot swap keeps instances but not graphs or the pool: register and plan again.
            if (TextureGraphSystem.Handle.Generation != _generation)
            {
                _running = false;
                Rebuild();
                return;
            }
            var executor = TextureGraphExecutor.Shared;
            if (!_running)
            {
                if (_overridesChanged) ApplyOverrides();
                if (!_dirty || !executor.Begin(_instance, Apply)) return;
                _dirty = false;
                _running = true;
            }
            // Edit mode has no steady Update: finish at once so the plan does not stay open.
            if (executor.Step(Application.isPlaying ? passesPerFrame : int.MaxValue)) _running = false;
        }

        void Apply(List<TextureGraphResult> results)
        {
            foreach (var r in results)
            {
                if (_results.TryGetValue(r.NameId, out var old)) Release(old);
                _results[r.NameId] = r.Texture;
            }
            if (targetRenderer == null) return;
            _block = _block ?? new MaterialPropertyBlock();
            targetRenderer.GetPropertyBlock(_block);
            foreach (var t in targets)
                if (_results.TryGetValue(AgesCore.NameId(t.output), out var rt)) _block.SetTexture(t.property, rt);
            targetRenderer.SetPropertyBlock(_block);
        }

        void Teardown()
        {
            if (_running) { TextureGraphExecutor.Shared.Cancel(); _running = false; }
            var handle = TextureGraphSystem.Handle;
            if (handle.IsAttached)
            {
                if (_instance.id != 0) handle.Api.instance_destroy(handle.Context, _instance);
                if (_graphId != 0) handle.Api.graph_unregister(handle.Context, _graphId);
            }
            _instance = default;
            _graphId = 0;
            foreach (var rt in _results.Values) Release(rt);
            _results.Clear();
            if (targetRenderer != null) targetRenderer.SetPropertyBlock(null);
        }

        static void Release(RenderTexture rt)
        {
            if (rt == null) return;
            rt.Release();
            if (Application.isPlaying) Destroy(rt); else DestroyImmediate(rt);
        }
    }
}
