// CONTRACT FILE (lead-owned). Scene component: registers one instance with VGScene.
// For thousands of instances without GameObjects, call VGScene.AddInstance directly.
using UnityEngine;

namespace VirtualGeometry
{
    [ExecuteAlways, DisallowMultipleComponent]
    public sealed class VirtualGeometryRenderer : MonoBehaviour
    {
        public VGMeshAsset mesh;
        public Color baseColor = new Color(0.8f, 0.8f, 0.8f, 1f);
        [Range(0, 1)] public float metallic;
        [Range(0, 1)] public float smoothness = 0.5f;
        [Tooltip("Draw both faces (leaves, cards, open shells). Off: back faces are culled, as by URP Lit with Render Face Front.")]
        public bool twoSided;
        [Tooltip("Masked: pixels whose base alpha (colour alpha x base map alpha) is below the cutoff are not drawn (rasterisers and shadows).")]
        public bool alphaClip;
        [Range(0, 1)] public float alphaCutoff = 0.5f;
        [Tooltip("Slices of VGGpuRaster.BaseMaps / NormalMaps / MaskMaps; -1 = none.")]
        public int baseMapSlice = -1;
        public int normalMapSlice = -1;
        public int maskMapSlice = -1;
        public float normalScale = 1f;
        [Range(0, 1)] public float occlusionStrength = 1f;
        [Tooltip("UV0 tiling (xy) and offset (zw), as URP's _BaseMap_ST.")]
        public Vector4 tilingOffset = new Vector4(1f, 1f, 0f, 0f);

        [Tooltip("Optional ordinary renderer shown instead when VGScene.Enabled is false (compare toggle / unsupported GPU).")]
        public Renderer fallbackRenderer;

        int m_Handle = -1;

        void OnEnable()
        {
            if (mesh != null) m_Handle = VGScene.AddInstance(mesh, transform.localToWorldMatrix, new[] { Material() });
            transform.hasChanged = false;
        }

        void OnDisable()
        {
            VGScene.RemoveInstance(m_Handle);
            m_Handle = -1;
        }

        void OnValidate()
        {
            if (!isActiveAndEnabled) return;
            OnDisable();
            OnEnable();
        }

        void LateUpdate()
        {
            if (fallbackRenderer != null && fallbackRenderer.enabled == VGScene.Enabled) fallbackRenderer.enabled = !VGScene.Enabled;
            if (m_Handle >= 0 && transform.hasChanged)
            {
                VGScene.UpdateInstance(m_Handle, transform.localToWorldMatrix);
                transform.hasChanged = false;
            }
        }

        static uint Slice(int s) => s < 0 ? VGConstants.InvalidIndex : (uint)s;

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
}
