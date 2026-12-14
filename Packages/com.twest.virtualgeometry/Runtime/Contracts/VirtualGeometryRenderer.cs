// CONTRACT FILE (lead-owned). Scene component: registers one instance with VGScene.
// For thousands of instances without GameObjects, call VGScene.AddInstance directly.
using UnityEngine;

namespace VirtualGeometry
{
    [ExecuteAlways, DisallowMultipleComponent]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]   // nearViewer is set by the game and kept across Play sessions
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

        [Tooltip("Optional ordinary renderer shown instead when VGScene.Enabled is false (compare toggle / unsupported GPU). " +
                 "Its enabled flag stays the game's: switching it off hides the virtual geometry too.")]
        public Renderer fallbackRenderer;

        [Tooltip("Optional LOD group the ordinary meshes belong to. While virtual geometry draws the object, every renderer of the " +
                 "group is hidden (the cluster hierarchy replaces all its levels and its culling distance); when VG is off the group works as before.")]
        public LODGroup fallbackLodGroup;

        [Tooltip("Closer than this to the viewer (m), the ordinary renderer draws instead, with its own materials, shadows and LOD group; " +
                 "farther away, virtual geometry draws. For objects whose ordinary look (custom shaders, weathering) virtual geometry cannot match. " +
                 "0 = virtual geometry at every distance.")]
        [Min(0)] public float nearFallbackDistance;

        /// <summary>Where <see cref="nearFallbackDistance"/> is measured from; the main camera when null.</summary>
        public static Transform nearViewer;

        // 0: saved by 0.1.0, which switched the fallback off through enabled (edit-mode saves kept it off). 1: forceRenderingOff.
        [SerializeField, HideInInspector] int m_FallbackVersion;

        int m_Handle = -1;
        bool m_Hiding;                 // this component currently hides its fallback (and holds a hide on the LOD group)
        bool m_Near;                   // inside the near fallback distance: the ordinary renderer draws

        /// <summary>True while the viewer is inside <see cref="nearFallbackDistance"/> and the ordinary renderer draws the object.</summary>
        public bool IsNear => m_Near;

        /// <summary>True while the object is shown: the game hides it by switching its ordinary renderer off.</summary>
        bool Shown => fallbackRenderer == null || fallbackRenderer.enabled;

        void OnEnable()
        {
            MigrateFallback();
            UpdateNear();
            if (mesh != null && Shown && !m_Near) m_Handle = VGScene.AddInstance(mesh, transform.localToWorldMatrix, Materials());
            transform.hasChanged = false;
            UpdateFallback();
        }

        void OnDisable()
        {
            VGScene.RemoveInstance(m_Handle);
            m_Handle = -1;
            SetHiding(false);
        }

        void MigrateFallback()
        {
            if (m_FallbackVersion >= 1) return;
            if (fallbackRenderer != null && !fallbackRenderer.enabled) fallbackRenderer.enabled = true;
            m_FallbackVersion = 1;
        }

        // VG owns the object's pixels while the scene draws VG and this object has data, whether the game shows it or not.
        void UpdateFallback() => SetHiding(isActiveAndEnabled && VGScene.Enabled && mesh != null && !m_Near);

        void UpdateNear()
        {
            if (nearFallbackDistance <= 0f) { m_Near = false; return; }
            var cam = nearViewer != null ? nearViewer : (Camera.main != null ? Camera.main.transform : null);
            if (cam == null) { m_Near = false; return; }
            Vector3 c = fallbackRenderer != null ? fallbackRenderer.bounds.center : transform.position;
            float d = nearFallbackDistance * (m_Near ? 1.1f : 1f);   // hysteresis: an object at the edge does not switch every frame
            m_Near = (c - cam.position).sqrMagnitude < d * d;
        }

        void SetHiding(bool hide)
        {
            if (fallbackRenderer != null && fallbackRenderer.forceRenderingOff != hide) fallbackRenderer.forceRenderingOff = hide;
            if (hide == m_Hiding) return;
            m_Hiding = hide;
            if (fallbackLodGroup != null) VGLodGroupHides.Change(fallbackLodGroup, hide ? 1 : -1);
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
            // The game shows and hides the object through its ordinary renderer's enabled flag; the instance follows it.
            UpdateNear();
            bool shown = Shown && !m_Near;
            if (mesh != null && shown && m_Handle < 0) { m_Handle = VGScene.AddInstance(mesh, transform.localToWorldMatrix, Materials()); transform.hasChanged = false; }
            else if (!shown && m_Handle >= 0) { VGScene.RemoveInstance(m_Handle); m_Handle = -1; }
            UpdateFallback();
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
