// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Moves the demo's lights on fixed orbits and shows the frame time in play mode.
using Ages.ManyLight;
using UnityEngine;
using UnityEngine.Rendering;
#if UNITY_EDITOR
using UnityEditor;
#endif

namespace Ages.ManyLight.Demo
{
    public sealed class ManyLightDemo : MonoBehaviour
    {
        float _smoothed;
        RenderPipelineAsset _previous;
        bool _switched;

        // The scene needs the many-light renderer feature. A project that has no render pipeline, or one without
        // the feature, would show a black Game view, so play mode switches to the demo's own asset for its run.
        void OnEnable()
        {
#if UNITY_EDITOR
            var current = GraphicsSettings.currentRenderPipeline as UnityEngine.Rendering.Universal.UniversalRenderPipelineAsset;
            if (current != null && HasFeature(current)) return;
            var demo = AssetDatabase.LoadAssetAtPath<RenderPipelineAsset>("Assets/AgesManyLightDemo/DemoURP.asset");
            if (demo == null) { Debug.LogWarning("[ages] ManyLightDemo: Assets/AgesManyLightDemo/DemoURP.asset is missing; the Game view will stay black."); return; }
            _previous = QualitySettings.renderPipeline;
            QualitySettings.renderPipeline = demo;
            _switched = true;
            Debug.Log("[ages] ManyLightDemo: the project's render pipeline has no many-light feature; using the demo's URP asset for this run.");
#endif
        }

        void OnDisable()
        {
            if (!_switched) return;
            QualitySettings.renderPipeline = _previous;
            _switched = false;
        }

#if UNITY_EDITOR
        static bool HasFeature(UnityEngine.Rendering.Universal.UniversalRenderPipelineAsset asset)
        {
            var list = new SerializedObject(asset).FindProperty("m_RendererDataList");
            for (int i = 0; i < list.arraySize; i++)
                if (list.GetArrayElementAtIndex(i).objectReferenceValue is UnityEngine.Rendering.Universal.ScriptableRendererData data)
                    foreach (var f in data.rendererFeatures) if (f is AgesManyLightRendererFeature) return true;
            return false;
        }
#endif

        void Update()
        {
            SetTime(Time.time);
            _smoothed = Mathf.Lerp(_smoothed <= 0f ? Time.unscaledDeltaTime : _smoothed, Time.unscaledDeltaTime, 0.05f);
        }

        /// <summary>Puts every child light where it is at this time.</summary>
        public void SetTime(float time)
        {
            for (int i = 0; i < transform.childCount; i++)
            {
                var light = transform.GetChild(i);
                // Orbit parameters from the index: the same path on every run.
                float a = Hash(i, 1), b = Hash(i, 2), c = Hash(i, 3), d = Hash(i, 4);
                var centre = new Vector3(Mathf.Lerp(-15f, 15f, (i % 25 + a) / 25f), 0.25f + 0.95f * b * b,
                                         Mathf.Lerp(-9f, 9f, (i / 25 + d) / Mathf.Ceil(transform.childCount / 25f)));
                float angle = a * 6.2831853f + time * Mathf.Lerp(0.4f, 1.3f, c) * (i % 2 == 0 ? 1f : -1f);
                float radius = Mathf.Lerp(0.5f, 1.6f, d);
                light.position = centre + new Vector3(Mathf.Cos(angle) * radius, 0.2f * Mathf.Sin(angle * 2f), Mathf.Sin(angle) * radius);
                light.rotation = Quaternion.Euler(65f, angle * Mathf.Rad2Deg, 0f);
            }
        }

        static float Hash(int i, int k) => Mathf.Repeat(Mathf.Sin(i * 12.9898f + k * 78.233f) * 43758.5453f, 1f);

        void OnGUI() =>
            GUI.Label(new Rect(12, 8, 600, 24), $"{transform.childCount} lights   frame {_smoothed * 1000f:0.0} ms");
    }
}
