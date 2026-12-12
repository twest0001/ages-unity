// CONTRACT FILE (lead-owned). Scene component: registers one instance with VGScene.
// For thousands of instances without GameObjects, call VGScene.AddInstance directly.
using UnityEngine;

namespace VirtualGeometry
{
    [ExecuteAlways, DisallowMultipleComponent]
    [UnityEngine.Icon("Packages/com.twest.virtualgeometry/Editor/Icons/AgesVirtualgeometryComponent.png")]
    public sealed class VirtualGeometryRenderer : MonoBehaviour
    {
        [Tooltip("Virtual geometry mesh this component draws.")]
        public VGMeshAsset mesh;
        [Tooltip("Base color; the alpha multiplies the base map alpha for the alpha test.")]
        public Color baseColor = new Color(0.8f, 0.8f, 0.8f, 1f);
        [Tooltip("Metallic amount, 0 to 1; used when there is no mask map.")]
        [Range(0, 1)] public float metallic;
        [Tooltip("Smoothness, 0 to 1; higher is shinier.")]
        [Range(0, 1)] public float smoothness = 0.5f;
        [Tooltip("Draw both faces (leaves, cards, open shells). Off: back faces are culled, as by URP Lit with Render Face Front.")]
        public bool twoSided;
        [Tooltip("Masked: pixels whose base alpha (color alpha x base map alpha) is below the cutoff are not drawn (rasterisers and shadows).")]
        public bool alphaClip;
        [Tooltip("Alpha value, 0 to 1, below which pixels are not drawn when alpha clip is on.")]
        [Range(0, 1)] public float alphaCutoff = 0.5f;
        [Tooltip("Slices of VGGpuRaster.BaseMaps / NormalMaps / MaskMaps; -1 = none.")]
        public int baseMapSlice = -1;
        [Tooltip("Slice of the normal map array to use; -1 means no normal map.")]
        public int normalMapSlice = -1;
        [Tooltip("Slice of the mask map array to use; -1 means no mask map.")]
        public int maskMapSlice = -1;
        [Tooltip("Strength of the normal map; 1 is unchanged.")]
        public float normalScale = 1f;
        [Tooltip("Strength of the occlusion from the mask map, 0 to 1.")]
        [Range(0, 1)] public float occlusionStrength = 1f;
        [Tooltip("UV0 tiling (xy) and offset (zw), as URP's _BaseMap_ST.")]
        public Vector4 tilingOffset = new Vector4(1f, 1f, 0f, 0f);

        [Tooltip("Materials of the mesh's second and further material slots (submeshes). Slot 0 uses the fields above; a slot past the end of this list uses the last entry.")]
        public VGSlotMaterial[] slotMaterials = System.Array.Empty<VGSlotMaterial>();

        [Tooltip("Optional ordinary renderer shown instead when VGScene.Enabled is false (compare toggle / unsupported GPU).")]
        public Renderer fallbackRenderer;

        int m_Handle = -1;

        void OnEnable()
        {
            if (mesh != null) m_Handle = VGScene.AddInstance(mesh, transform.localToWorldMatrix, Materials());
            transform.hasChanged = false;
        }

        void OnDisable()
        {
            VGScene.RemoveInstance(m_Handle);
            m_Handle = -1;
        }

        /// <summary>Registers the instance again with the current materials (after code changed slices or colors).</summary>
        public void Refresh()
        {
            if (!isActiveAndEnabled) return;
            OnDisable();
            OnEnable();
        }

        void OnValidate()
        {
            if (!isActiveAndEnabled) return;
            OnDisable();
            OnEnable();
        }

        void LateUpdate()
        {
            // The ordinary mesh is hidden only while VG really draws this object: a missing mesh or a full scene keeps it visible.
            bool drawn = VGScene.Enabled && m_Handle >= 0;
            if (fallbackRenderer != null && fallbackRenderer.enabled == drawn) fallbackRenderer.enabled = !drawn;
            if (m_Handle >= 0 && transform.hasChanged)
            {
                VGScene.UpdateInstance(m_Handle, transform.localToWorldMatrix);
                transform.hasChanged = false;
            }
        }

        static uint Slice(int s) => s < 0 ? VGConstants.InvalidIndex : (uint)s;

        VGMaterial[] Materials()
        {
            int n = slotMaterials == null ? 0 : slotMaterials.Length;
            var result = new VGMaterial[1 + n];
            result[0] = Material();
            for (int i = 0; i < n; i++)
            {
                var slot = slotMaterials[i] ?? new VGSlotMaterial();
                var m = VGMaterial.Default;
                m.baseColor = VGMaterial.ShaderColor(slot.baseColor);
                m.metallic = slot.metallic;
                m.smoothness = slot.smoothness;
                m.TwoSided = slot.twoSided;
                m.AlphaClip = slot.alphaClip;
                m.AlphaCutoff = slot.alphaCutoff;
                m.uvScaleOffset = slot.tilingOffset;
                m.baseMapSlice = Slice(slot.baseMapSlice);
                m.normalMapSlice = Slice(slot.normalMapSlice);
                m.maskMapSlice = Slice(slot.maskMapSlice);
                m.normalScale = slot.normalScale;
                m.occlusionStrength = slot.occlusionStrength;
                result[1 + i] = m;
            }
            return result;
        }

        VGMaterial Material()
        {
            var m = VGMaterial.Default;
            m.baseColor = VGMaterial.ShaderColor(baseColor);
            m.metallic = metallic;
            m.smoothness = smoothness;
            m.TwoSided = twoSided;
            m.AlphaClip = alphaClip;
            m.AlphaCutoff = alphaCutoff;
            m.baseMapSlice = Slice(baseMapSlice);
            m.normalMapSlice = Slice(normalMapSlice);
            m.maskMapSlice = Slice(maskMapSlice);
            m.normalScale = normalScale;
            m.occlusionStrength = occlusionStrength;
            m.uvScaleOffset = tilingOffset;
            return m;
        }
    }

    /// <summary>Surface values of one extra material slot of a <see cref="VirtualGeometryRenderer"/> (no texture maps).</summary>
    [System.Serializable]
    public sealed class VGSlotMaterial
    {
        [Tooltip("Base color; the alpha multiplies the alpha for the alpha test.")]
        public Color baseColor = new Color(0.8f, 0.8f, 0.8f, 1f);
        [Tooltip("Metallic amount, 0 to 1.")]
        [Range(0, 1)] public float metallic;
        [Tooltip("Smoothness, 0 to 1; higher is shinier.")]
        [Range(0, 1)] public float smoothness = 0.5f;
        [Tooltip("Draw both faces.")]
        public bool twoSided;
        [Tooltip("Pixels whose alpha is below the cutoff are not drawn.")]
        public bool alphaClip;
        [Tooltip("Alpha value, 0 to 1, below which pixels are not drawn when alpha clip is on.")]
        [Range(0, 1)] public float alphaCutoff = 0.5f;
        [Tooltip("UV0 tiling (xy) and offset (zw).")]
        public Vector4 tilingOffset = new Vector4(1f, 1f, 0f, 0f);
        [Tooltip("Slice of the texture set's base maps; -1 = none.")]
        public int baseMapSlice = -1;
        [Tooltip("Slice of the texture set's normal maps; -1 = none.")]
        public int normalMapSlice = -1;
        [Tooltip("Slice of the texture set's mask maps; -1 = none.")]
        public int maskMapSlice = -1;
        [Tooltip("Strength of the normal map; 1 is unchanged.")]
        public float normalScale = 1f;
        [Tooltip("Strength of the occlusion from the mask map, 0 to 1.")]
        [Range(0, 1)] public float occlusionStrength = 1f;
    }
}
