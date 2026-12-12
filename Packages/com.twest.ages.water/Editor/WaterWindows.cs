// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Water.Editor
{
    /// <summary>A wave asset's parameters beside a cross-section of the sea it makes.</summary>
    [AgesCapture(900, 720, Name = "water-wave-editor")]
    sealed class WaveEditorWindow : AgesWindow
    {
        const int Samples = 200;
        const float Length = 120f;

        [SerializeField] AgesWaterWavesAsset asset;
        PlotView m_Plot;
        VisualElement m_Fields;
        int m_Series = -1;
        AgesWaterWave[] m_Waves = new AgesWaterWave[(int)AgesWaterH.AGES_WATER_MAX_WAVES];
        int m_Count, m_Version = -1;
        AgesWaterWavesAsset m_Built;

        protected override string SystemName => WaterSystem.Name;
        protected override string SystemPackage => WaterSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.water/README.md";
        protected override int RefreshMs => 50;

        [AgesTool(WaterSystem.Package, "Wave Editor")]
        [MenuItem("Window/AGES/Water/Wave Editor")]
        static void OpenEmpty() => Show(Selection.activeObject as AgesWaterWavesAsset);

        public static void Show(AgesWaterWavesAsset target)
        {
            var window = GetWindow<WaveEditorWindow>();
            window.titleContent = new GUIContent("Wave Editor");
            if (target != null) window.asset = target;
            window.m_Version = -1;
            window.Refresh();
        }

        protected override void BuildContent(VisualElement content)
        {
            if (asset == null) asset = Selection.activeObject as AgesWaterWavesAsset;
            var picker = new ObjectField("Wave set") { objectType = typeof(AgesWaterWavesAsset), value = asset };
            picker.RegisterValueChangedCallback(e => asset = e.newValue as AgesWaterWavesAsset);
            content.Add(picker);
            m_Plot = new PlotView { Unit = " m" };
            m_Series = m_Plot.AddSeries("height along the wind", Samples);
            content.Add(m_Plot);
            m_Fields = new ScrollView();
            m_Fields.style.flexGrow = 1;
            content.Add(m_Fields);
            m_Built = null;
        }

        protected override void OnRefresh()
        {
            if (m_Plot == null) return;
            if (asset != m_Built)
            {
                m_Built = asset;
                m_Version = -1;
                m_Fields.Clear();
                if (asset != null) m_Fields.Add(new InspectorElement(asset));
            }
            if (asset == null) return;
            if (m_Version != asset.Version) Rebuild();

            // A plain cosine sum: the shape, without the sideways crowding of the crests.
            double time = EditorApplication.timeSinceStartup;
            float heading = asset.windDegrees * Mathf.Deg2Rad;
            for (int i = 0; i < Samples; ++i)
            {
                float x = Length * i / (Samples - 1), height = 0f;
                for (int w = 0; w < m_Count; ++w)
                {
                    var wave = m_Waves[w];
                    float k = 2f * Mathf.PI / wave.wavelength_m;
                    float along = x * (wave.dir_x * Mathf.Cos(heading) + wave.dir_y * Mathf.Sin(heading));
                    height += wave.amplitude_m * Mathf.Cos((float)(k * along - Mathf.Sqrt(9.8f * k) * (time % 3600.0)));
                }
                m_Plot.Push(m_Series, height);
            }
        }

        unsafe void Rebuild()
        {
            m_Version = asset.Version;
            m_Count = 0;
            if (!WaterSystem.TryOpen()) return;
            var handle = WaterSystem.Handle;
            handle.Complete();
            ref var api = ref handle.Api;
            AgesWaterWaves set;
            if (asset.Create(ref api, handle.Context, &set) != AgesAbiH.AGES_OK) return;
            uint count;
            fixed (AgesWaterWave* p = m_Waves)
                if (api.waves_get(handle.Context, set, p, (uint)m_Waves.Length, &count) == AgesAbiH.AGES_OK)
                    m_Count = (int)count;
            api.waves_destroy(handle.Context, set);
        }
    }

    /// <summary>What the manager holds, in Play mode.</summary>
    [AgesCapture(760, 560, Name = "water-debugger")]
    sealed class WaterDebuggerWindow : AgesWindow
    {
        Label m_Text;
        readonly StringBuilder m_Builder = new StringBuilder();

        protected override string SystemName => WaterSystem.Name;
        protected override string SystemPackage => WaterSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.water/README.md";
        protected override int RefreshMs => 250;

        [AgesTool(WaterSystem.Package, "Water Debugger")]
        [MenuItem("Window/AGES/Water/Water Debugger")]
        public static WaterDebuggerWindow Open()
        {
            var w = GetWindow<WaterDebuggerWindow>();
            w.titleContent = new GUIContent("Water Debugger");
            return w;
        }

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView();
            scroll.style.flexGrow = 1;
            m_Text = new Label();
            m_Text.style.whiteSpace = WhiteSpace.Normal;
            scroll.Add(m_Text);
            content.Add(scroll);
        }

        protected override void OnRefresh()
        {
            if (m_Text == null) return;
            var manager = AgesWaterManager.Instance;
            if (manager == null || !manager.IsReady)
            {
                m_Text.text = "Enter Play mode with a Water Manager in the scene.";
                return;
            }
            m_Builder.Clear();
            m_Builder.AppendLine($"Wave time {manager.WaveTime:0.00} s, change {manager.ChangeCounter}");
            m_Builder.AppendLine().AppendLine("Bodies");
            foreach (var v in FindObjectsByType<AgesWaterVolume>())
                m_Builder.AppendLine($"  {v.name}: {v.GetType().Name}, {v.points.Count} points{(v.NativeId == 0 ? ", not registered" : "")}");
            m_Builder.AppendLine().AppendLine("Floaters");
            foreach (var b in FindObjectsByType<AgesBuoyancy>())
                m_Builder.AppendLine($"  {b.name}: {(b.IsInWater ? "in water" : "dry")}, submerged {b.SubmergedFraction:P0}, immersion {b.Immersion:0.00} m");
            m_Text.text = m_Builder.ToString();
        }
    }
}
