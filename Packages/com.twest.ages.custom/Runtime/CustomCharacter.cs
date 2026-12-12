// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Custom
{
    /// <summary>A value that differs from the model's default.</summary>
    [Serializable]
    public struct CustomParameterValue
    {
        [Tooltip("Name of the model parameter this value overrides.")]
        public string name;
        [Tooltip("Integer value, used for integer, option, and bool parameters.")]
        public int i;
        [Tooltip("Vector value, used for float, vector, and color parameters.")]
        public Vector4 v;
    }

    /// <summary>
    /// Builds skinned meshes and textures from a <see cref="CustomCharacterModel"/> and its
    /// parameter values. The generated objects are not saved with the scene.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the shared fallback material and texture cache live as long as the library
    [ExecuteAlways]
    [AddComponentMenu("AGES/Custom Characters/Custom Character")]
    [UnityEngine.Icon("Packages/com.twest.ages.custom/Editor/Icons/AgesCustomComponent.png")]
    public sealed class CustomCharacter : MonoBehaviour
    {
        [Tooltip("Compiled character model this component builds meshes and textures from.")]
        [SerializeField] CustomCharacterModel m_Model;
        [Tooltip("Index of the model state that is built.")]
        [SerializeField] int m_State;
        [SerializeField, Tooltip("Most detailed LOD to build.")] int m_FirstLod;
        [SerializeField, Tooltip("Drop this many of the largest mips of every texture.")] int m_MipsToSkip;
        [Tooltip("Parameter values that differ from the model's defaults.")]
        [SerializeField] List<CustomParameterValue> m_Values = new List<CustomParameterValue>();

        GameObject m_Root;
        readonly List<Mesh> m_Meshes = new List<Mesh>();
        List<(ulong, bool)> m_Textures = new List<(ulong, bool)>();
        static Material s_Fallback;

        internal ulong InstanceId;
        internal bool Dirty { get; private set; }

        /// <summary>Empty when the last build succeeded.</summary>
        public string Status { get; internal set; } = "";
        public double LastBuildMilliseconds { get; internal set; }
        public ulong LastBuildBytes { get; internal set; }
        public event Action Built;

        public CustomCharacterModel Model
        {
            get => m_Model;
            set { if (m_Model == value) return; m_Model = value; CustomCharacterWorld.ReleaseInstance(this); MarkDirty(); }
        }

        public int State
        {
            get => m_State;
            set { if (m_State == value) return; m_State = value; MarkDirty(); }
        }

        public int FirstLod => Mathf.Max(0, m_FirstLod);
        public int MipsToSkip => Mathf.Max(0, m_MipsToSkip);
        public IReadOnlyList<CustomParameterValue> Values => m_Values;

        /// <summary>The value in use: the override, else the model's default.</summary>
        public CustomParameterValue GetValue(string name)
        {
            foreach (var v in m_Values)
                if (v.name == name) return v;
            int p = m_Model != null ? m_Model.IndexOfParameter(name) : -1;
            if (p < 0) return new CustomParameterValue { name = name };
            var d = m_Model.Parameters[p];
            return new CustomParameterValue { name = name, i = d.defaultInt, v = d.defaultVector };
        }

        public void SetValue(CustomParameterValue value)
        {
            int at = m_Values.FindIndex(v => v.name == value.name);
            if (at < 0) m_Values.Add(value);
            else if (m_Values[at].i == value.i && m_Values[at].v == value.v) return;
            else m_Values[at] = value;
            MarkDirty();
        }

        public void SetBool(string name, bool on) => SetValue(new CustomParameterValue { name = name, i = on ? 1 : 0 });
        public void SetOption(string name, int value) => SetValue(new CustomParameterValue { name = name, i = value });
        public void SetFloat(string name, float value) => SetValue(new CustomParameterValue { name = name, v = new Vector4(value, 0, 0, 0) });
        /// <summary>`linear` is a linear-space colour.</summary>
        public void SetColor(string name, Color linear) => SetValue(new CustomParameterValue { name = name, v = linear });

        public void ResetParameters()
        {
            m_Values.Clear();
            MarkDirty();
        }

        public void Randomize(int seed)
        {
            if (m_Model == null) return;
            var random = new System.Random(seed);
            m_Values.Clear();
            foreach (var p in m_Model.Parameters)
            {
                var value = new CustomParameterValue { name = p.name };
                switch (p.type)
                {
                    case AgesCustomH.AGES_CUSTOM_PARAM_BOOL: value.i = random.Next(2); break;
                    case AgesCustomH.AGES_CUSTOM_PARAM_ENUM:
                        if (p.options == null || p.options.Length == 0) continue;
                        value.i = p.options[random.Next(p.options.Length)].value;
                        break;
                    case AgesCustomH.AGES_CUSTOM_PARAM_SCALAR:
                        value.v.x = Mathf.Lerp(p.min, p.max, (float)random.NextDouble());
                        break;
                    case AgesCustomH.AGES_CUSTOM_PARAM_COLOR:
                        var c = Color.HSVToRGB((float)random.NextDouble(), (float)random.NextDouble(), (float)random.NextDouble()).linear;
                        value.v = new Vector4(c.r, c.g, c.b, 1f);
                        break;
                    default: continue;
                }
                m_Values.Add(value);
            }
            MarkDirty();
        }

        /// <summary>Queues a rebuild.</summary>
        public void MarkDirty()
        {
            Dirty = true;
            if (isActiveAndEnabled) CustomCharacterWorld.Add(this);
        }

        /// <summary>Builds and applies before returning (tools and tests). False: see <see cref="Status"/>.</summary>
        public bool BuildNow() => CustomCharacterWorld.BuildNow(this);

        internal void TakeDirty() => Dirty = false;
        internal void RaiseBuilt() => Built?.Invoke();

        void OnEnable() => MarkDirty();
        void OnValidate() { Dirty = true; if (isActiveAndEnabled) CustomCharacterWorld.Add(this); }

        void OnDisable() => CustomCharacterWorld.Remove(this);

        void OnDestroy() => ClearGenerated();

        // ---- applying a build ------------------------------------------------------

        void ClearGenerated()
        {
            CustomBuildReader.Destroy(m_Root);
            m_Root = null;
            foreach (var mesh in m_Meshes) CustomBuildReader.Destroy(mesh);
            m_Meshes.Clear();
            foreach (var key in m_Textures) CustomBuildReader.ReleaseTexture(key);
            m_Textures.Clear();
        }

        static Transform Child(string name, Transform parent)
        {
            var go = new GameObject(name) { hideFlags = HideFlags.DontSave };
            go.transform.SetParent(parent, false);
            return go.transform;
        }

        static Material Fallback()
        {
            if (s_Fallback != null) return s_Fallback;
            var pipeline = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline;
            s_Fallback = pipeline != null ? pipeline.defaultMaterial : new Material(Shader.Find("Standard")) { hideFlags = HideFlags.DontSave };
            return s_Fallback;
        }

        internal unsafe void Apply(AgesCustomBuild build)
        {
            var h = CustomLibrary.Handle;
            var info = new AgesCustomBuildInfo
            {
                size = (uint)sizeof(AgesCustomBuildInfo), version = AgesCustomH.AGES_CUSTOM_BUILD_INFO_VERSION,
            };
            AgesCore.Check(h.Api.build_info(h.Context, build, &info), "ages_custom build_info");

            // Textures of the previous build are released last, so unchanged ones are reused.
            var oldTextures = m_Textures;
            m_Textures = new List<(ulong, bool)>();
            var textures = new Dictionary<(uint image, bool linear), Texture2D>();
            CustomBuildReader.Destroy(m_Root);
            foreach (var mesh in m_Meshes) CustomBuildReader.Destroy(mesh);
            m_Meshes.Clear();
            m_Root = Child("Generated", transform).gameObject;

            for (uint c = 0; c < info.component_count; c++)
            {
                var ci = new AgesCustomComponentInfo
                {
                    size = (uint)sizeof(AgesCustomComponentInfo), version = AgesCustomH.AGES_CUSTOM_COMPONENT_INFO_VERSION,
                };
                AgesCore.Check(h.Api.component_info(h.Context, build, c, &ci), "ages_custom component_info");
                var component = Child(m_Model.NameOf(ci.name_id), m_Root.transform);

                var bones = CustomBuildReader.Bones(build, c, ci.bone_count);
                var transforms = new Transform[bones.Length];
                var bindposes = new Matrix4x4[bones.Length];
                var toRoot = new Matrix4x4[bones.Length];
                for (int b = 0; b < bones.Length; b++)
                {
                    var bone = bones[b];
                    var t = bone.bind_local;
                    var position = new Vector3(t.pos.x, t.pos.y, t.pos.z);
                    var rotation = new Quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w);
                    var scale = new Vector3(t.scale.x, t.scale.y, t.scale.z);
                    bool root = bone.parent < 0 || bone.parent >= b;
                    transforms[b] = Child(m_Model.NameOf(bone.name_id), root ? component : transforms[bone.parent]);
                    transforms[b].localPosition = position;
                    transforms[b].localRotation = rotation;
                    transforms[b].localScale = scale;
                    var local = Matrix4x4.TRS(position, rotation, scale);
                    toRoot[b] = root ? local : toRoot[bone.parent] * local;
                    bindposes[b] = toRoot[b].inverse;
                }

                var lods = new List<Renderer>();
                for (uint l = 0; l < ci.lod_count; l++)
                {
                    var li = new AgesCustomLodInfo
                    {
                        size = (uint)sizeof(AgesCustomLodInfo), version = AgesCustomH.AGES_CUSTOM_LOD_INFO_VERSION,
                    };
                    AgesCore.Check(h.Api.lod_info(h.Context, build, c, l, &li), "ages_custom lod_info");
                    if (li.vertex_count == 0 || li.surface_count == 0) continue;
                    var mesh = CustomBuildReader.Mesh(build, c, l, li, bones.Length > 0 ? bindposes : null);
                    m_Meshes.Add(mesh);

                    var go = Child($"LOD{l}", component).gameObject;
                    Renderer renderer;
                    if (bones.Length > 0 && li.influences > 0)
                    {
                        var skinned = go.AddComponent<SkinnedMeshRenderer>();
                        skinned.sharedMesh = mesh;
                        skinned.bones = transforms;
                        skinned.rootBone = transforms[0];
                        renderer = skinned;
                    }
                    else
                    {
                        go.AddComponent<MeshFilter>().sharedMesh = mesh;
                        renderer = go.AddComponent<MeshRenderer>();
                    }
                    SetSurfaces(renderer, build, c, l, li.surface_count, textures);
                    lods.Add(renderer);
                }

                if (lods.Count > 1)
                {
                    var group = component.gameObject.AddComponent<LODGroup>();
                    var levels = new LOD[lods.Count];
                    for (int l = 0; l < lods.Count; l++)
                        levels[l] = new LOD(Mathf.Pow(0.4f, l + 1) * (l == lods.Count - 1 ? 0.1f : 1f), new[] { lods[l] });
                    group.SetLODs(levels);
                    group.RecalculateBounds();
                }
            }

            foreach (var key in oldTextures) CustomBuildReader.ReleaseTexture(key);
            LastBuildBytes = info.memory_bytes;
        }

        unsafe void SetSurfaces(Renderer renderer, AgesCustomBuild build, uint component, uint lod, uint count,
                                Dictionary<(uint, bool), Texture2D> textures)
        {
            var materials = new Material[count];
            var blocks = new MaterialPropertyBlock[count];
            for (uint s = 0; s < count; s++)
            {
                var surface = CustomBuildReader.Surface(build, component, lod, s);
                var material = m_Model.MaterialFor(surface.material_ref);
                materials[s] = material != null ? material : Fallback();
                var block = blocks[s] = new MaterialPropertyBlock();
                foreach (var entry in CustomBuildReader.Values(build, component, lod, s, surface.value_count))
                {
                    var value = entry;
                    string property = m_Model.NameOf(value.name_id);
                    if (value.type == AgesCustomH.AGES_CUSTOM_VALUE_SCALAR) block.SetFloat(property, value.f[0]);
                    // SetVector: the colour is already linear.
                    else if (value.type == AgesCustomH.AGES_CUSTOM_VALUE_COLOR)
                        block.SetVector(property, new Vector4(value.f[0], value.f[1], value.f[2], value.f[3]));
                    else if (value.type == AgesCustomH.AGES_CUSTOM_VALUE_IMAGE)
                    {
                        bool linear = property.Contains("Normal") || property.Contains("Bump") || property.Contains("Mask");
                        if (!textures.TryGetValue((value.image_index, linear), out var texture))
                        {
                            texture = CustomBuildReader.AcquireTexture(build, value.image_index, linear, out var key);
                            m_Textures.Add(key);
                            textures[(value.image_index, linear)] = texture;
                        }
                        block.SetTexture(property, texture);
                    }
                }
            }
            renderer.sharedMaterials = materials;
            for (int s = 0; s < blocks.Length; s++) renderer.SetPropertyBlock(blocks[s], s);
        }
    }
}
