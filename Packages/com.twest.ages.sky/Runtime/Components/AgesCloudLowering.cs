// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Components
{
    /// <summary>The lowering the cloud kernels read (set by <see cref="AgesCloudLowering"/>, bound per dispatch by the render pass).</summary>
    internal static class SkyCloudLocalState
    {
        public static Vector4 A, B, C, D;
        public static void Bind(CommandBuffer cmd, ComputeShader cs)
        {
            cmd.SetComputeVectorParam(cs, "AgesSkyCloudLocalA", A);
            cmd.SetComputeVectorParam(cs, "AgesSkyCloudLocalB", B);
            cmd.SetComputeVectorParam(cs, "AgesSkyCloudLocalC", C);
            cmd.SetComputeVectorParam(cs, "AgesSkyCloudLocalD", D);
        }
    }

    /// <summary>
    /// A local lowering of the volumetric cloud layer around this transform: the cloud base descends toward
    /// <see cref="loweredBaseM"/>, the lowered mass is solid and rotates about the vertical axis, and the noise is
    /// drawn in toward the core. It is drawn by the layer's own density model, so it shares the layer's lighting,
    /// cloud shadows and wind. Use it for a wall cloud, a rotating supercell base or any hanging cloud feature.
    /// While <see cref="strength"/> is above zero the layer is extended down to the lowered base; at zero the layer
    /// is exactly as authored.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent]
    [AddComponentMenu("AGES/Sky/Cloud Lowering")]
    public sealed class AgesCloudLowering : MonoBehaviour
    {
        [Range(0f, 1f), Tooltip("0 off, 1 the full lowering.")]
        public float strength;
        [Tooltip("Horizontal radius in meters of the lowering; it blends out to the layer's own base at this distance.")]
        public float radiusM = 600f;
        [Tooltip("Altitude in meters (above the sky's ground level) of the lowered cloud base at the center.")]
        public float loweredBaseM = 150f;
        [Tooltip("Rotation of the noise about the axis in radians per second (positive turns counter-clockwise seen from above).")]
        public float rotationRadPerSec = 0.05f;
        [Tooltip("Extra turn in radians toward the core (a spiral).")]
        public float twist = 1.6f;
        [Range(0f, 1f), Tooltip("How far the noise is drawn in toward the core.")]
        public float inflow = 0.25f;
        [Min(0f), Tooltip("Light the lowered cloud gives off on its own (the storm's lightning and the funnel's glow lighting it from inside), as emissive luminance per meter.")]
        public float glow;


        float _phase;
        bool _extended;
        float _nomBottomKm, _nomHeightKm, _setBottomKm, _setHeightKm;
        AgesVolumetricClouds _clouds;

        /// <summary>Phase of the rotation in radians (wrapped), for tests.</summary>
        public float Phase => _phase;

        void OnDisable() { Restore(); Off(); }

        void LateUpdate()
        {
            _clouds = _clouds != null ? _clouds : SkyRegistry<AgesVolumetricClouds>.First;
            if (_clouds == null || !_clouds.isActiveAndEnabled || strength <= 0.0005f) { Restore(); Off(); return; }
            var s = _clouds.settings;
            if (s == null) return;
            _phase = Mathf.Repeat(_phase + rotationRadPerSec * (Application.isPlaying ? Time.deltaTime : 0.02f), Mathf.PI * 2f * 1000f);
            float loweredKm = Mathf.Max(0.02f, loweredBaseM * 0.001f);
            if (!_extended || Mathf.Abs(s.layerBottomAltitudeKm - _setBottomKm) > 1e-5f || Mathf.Abs(s.layerHeightKm - _setHeightKm) > 1e-5f)
            {
                // First time, or the layer was retuned from outside: that is the new nominal layer
                if (!_extended || Mathf.Abs(s.layerBottomAltitudeKm - _setBottomKm) > 1e-5f || Mathf.Abs(s.layerHeightKm - _setHeightKm) > 1e-5f)
                { _nomBottomKm = s.layerBottomAltitudeKm; _nomHeightKm = s.layerHeightKm; }
            }
            float top = _nomBottomKm + _nomHeightKm;
            float bottom = Mathf.Min(_nomBottomKm, loweredKm - 0.01f);
            if (!_extended || !Mathf.Approximately(_setBottomKm, bottom) || !Mathf.Approximately(_setHeightKm, top - bottom))
            {
                _setBottomKm = bottom; _setHeightKm = top - bottom; _extended = true;
                s.layerBottomAltitudeKm = _setBottomKm; s.layerHeightKm = _setHeightKm;
                _clouds.MarkDirty();
            }
            var p = transform.position;
            // wrapped phase: the rotation is periodic in the noise, so a long storm does not wind the cloud up
            SkyCloudLocalState.A = new Vector4(p.x, p.y, p.z, strength);
            SkyCloudLocalState.B = new Vector4(radiusM, loweredKm, _setBottomKm, _setHeightKm);
            SkyCloudLocalState.C = new Vector4(_phase, twist, inflow, _nomBottomKm);
            SkyCloudLocalState.D = new Vector4(_nomHeightKm, glow, 0f, 0f);
        }

        void Restore()
        {
            if (!_extended) return;
            _extended = false;
            if (_clouds != null && _clouds.settings != null
                && Mathf.Abs(_clouds.settings.layerBottomAltitudeKm - _setBottomKm) < 1e-5f)
            {
                _clouds.settings.layerBottomAltitudeKm = _nomBottomKm;
                _clouds.settings.layerHeightKm = _nomHeightKm;
                _clouds.MarkDirty();
            }
        }

        static void Off()
        {
            SkyCloudLocalState.A = Vector4.zero;
        }
    }
}
