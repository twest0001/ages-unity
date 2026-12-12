// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Materials
{
    /// <summary>One parameter override of a bound instance.</summary>
    [Serializable]
    public struct MaterialOverride
    {
        [Tooltip("Entry indices from the root material down, for example 1 for the second layer.")]
        public int[] path;
        [Tooltip("Material attribute this override changes.")]
        public LayerAttribute attribute;
        [Tooltip("New value; colors are in linear space and scalar attributes use X.")]
        public Vector4 value;
    }

    /// <summary>Gives a renderer its own instance of a layered material.</summary>
    [ExecuteAlways, RequireComponent(typeof(Renderer))]
    [AddComponentMenu("AGES/Materials/Material Binder")]
    [UnityEngine.Icon("Packages/com.twest.ages.materials/Editor/Icons/AgesMaterialsComponent.png")]
    public sealed unsafe class AgesMaterialBinder : MonoBehaviour
    {
        static readonly int s_Base = Shader.PropertyToID("_AgesMatParamBase");
        static readonly int[] s_Textures = TextureIds();

        [Tooltip("Layered material this renderer gets its own instance of.")]
        public AgesLayeredMaterial material;
        [Tooltip("Optional. Its material replaces the one above; its overrides apply before the ones below.")]
        public AgesMaterialInstanceAsset instanceAsset;
        [Tooltip("Attribute values that replace those of the material for this renderer only.")]
        public List<MaterialOverride> overrides = new List<MaterialOverride>();

        internal AgesMatInstance Instance;
        internal int Page = -1;
        Material _runtime;
        Material _previous;

        AgesLayeredMaterial Source => instanceAsset != null ? instanceAsset.material : material;

        static int[] TextureIds()
        {
            var ids = new int[AgesMaterialsH.AGES_MAT_MAX_TEXTURES];
            for (int i = 0; i < ids.Length; ++i) ids[i] = Shader.PropertyToID("_AgesMatTex" + i);
            return ids;
        }

        public static uint EntryPath(params int[] indices)
        {
            uint path = 0;
            for (int i = 0; indices != null && i < indices.Length && i < 4; ++i)
                path |= (uint)(indices[i] + 1) << (8 * i);
            return path;
        }

        void OnEnable() => Create();
        void OnDisable() => Release();

#if UNITY_EDITOR
        void OnValidate()
        {
            // Materials cannot be destroyed from inside OnValidate.
            UnityEditor.EditorApplication.delayCall += () =>
            {
                if (this == null || !isActiveAndEnabled) return;
                Release();
                Create();
            };
        }
#endif

        void Create()
        {
            var source = Source;
            if (source == null || !source.RegisterAll() || !MaterialsSystem.TryGet(out var api, out var ctx)) return;
            AgesMatInstance instance;
            int r = api.instance_create(ctx, source.Id, null, &instance);
            if (r < 0)
            {
                Debug.LogError($"[ages:materials] {source.name}: {AgesCore.ResultName(r)}", this);
                return;
            }
            Instance = instance;
            Page = MaterialsRuntime.Bind(instance.id, this);
            ApplyOverrides(api, ctx);
            MaterialsRuntime.Upload(api, ctx, this);
            RefreshMaterial();
        }

        /// <summary>Sends <see cref="overrides"/> to the instance; call after changing them from code.</summary>
        public void ApplyOverrides()
        {
            if (Instance.id != 0 && MaterialsSystem.TryGet(out var api, out var ctx)) ApplyOverrides(api, ctx);
        }

        void ApplyOverrides(AgesMaterialsApi api, void* ctx)
        {
            AgesCore.Check(api.instance_reset(ctx, Instance), "instance_reset");
            if (instanceAsset != null) Send(api, ctx, instanceAsset.overrides);
            Send(api, ctx, overrides);
        }

        void Send(AgesMaterialsApi api, void* ctx, List<MaterialOverride> list)
        {
            foreach (var o in list)
            {
                var p = new AgesMatParam
                {
                    entry_path = EntryPath(o.path),
                    target = AgesMaterialsH.AGES_MAT_TARGET_ATTR,
                    index = (uint)o.attribute,
                    value = new AgesMatF4 { x = o.value.x, y = o.value.y, z = o.value.z, w = o.value.w },
                };
                AgesCore.Check(api.instance_set_params(ctx, Instance, &p, 1), "instance_set_params");
            }
        }

        internal void RefreshMaterial()
        {
            if (Instance.id == 0 || !MaterialsSystem.TryGet(out var api, out var ctx)) return;
            var info = new AgesMatCompiled
            {
                size = (uint)sizeof(AgesMatCompiled),
                version = AgesMaterialsH.AGES_MAT_COMPILED_VERSION,
            };
            if (api.instance_info(ctx, Instance, &info) < 0) return;
            var source = Source;
            if (source == null) return;
            var shader = source.FindShader(info.topology_hash);
            if (shader == null)
            {
                Debug.LogWarning($"[ages:materials] {source.name} has no shader for topology {info.topology_hash:x16}; " +
                                 "compile it in the material's inspector", this);
                return;
            }
            var renderer = GetComponent<Renderer>();
            if (_runtime == null)
            {
                _previous = renderer.sharedMaterial;
                _runtime = new Material(shader) { name = source.name, hideFlags = HideFlags.HideAndDontSave };
            }
            else _runtime.shader = shader;
            _runtime.SetFloat(s_Base, MaterialsRuntime.BaseOffset(Page));

            var slots = stackalloc AgesMatTextureSlot[(int)AgesMaterialsH.AGES_MAT_MAX_TEXTURES];
            uint count;
            if (api.instance_textures(ctx, Instance, slots, AgesMaterialsH.AGES_MAT_MAX_TEXTURES, &count) >= 0)
                for (int i = 0; i < count; ++i)
                    _runtime.SetTexture(s_Textures[i], MaterialTextures.Get(slots[i].texture_id));
            renderer.sharedMaterial = _runtime;
        }

        void Release()
        {
            if (Instance.id == 0) return;
            MaterialsRuntime.Unbind(Instance.id, Page);
            if (MaterialsSystem.TryGet(out var api, out var ctx)) api.instance_destroy(ctx, Instance);
            Instance = default;
            Page = -1;
            if (_runtime == null) return;
            var renderer = GetComponent<Renderer>();
            if (renderer != null && renderer.sharedMaterial == _runtime) renderer.sharedMaterial = _previous;
            if (Application.isPlaying) Destroy(_runtime);
            else DestroyImmediate(_runtime);
            _runtime = null;
        }
    }
}
