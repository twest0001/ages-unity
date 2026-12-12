// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Sky.Components;
using Ages.Sky.Rendering;
using UnityEditor;
using UnityEngine;
using UnityEngine.Profiling;
using UnityEngine.Rendering;
using UnityEngine.UIElements;

namespace Ages.Sky.Editor
{
    /// <summary>What the sky computed for a camera: LUTs, volume slices, sizes and timings.</summary>
    [AgesCapture(900, 700, Name = "sky-debugger")]
    public sealed class SkyDebugWindow : AgesWindow
    {
        protected override string SystemName => SkySystem.Name;
        protected override string SystemPackage => SkySystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.sky/Documentation~/index.md#debugger";
        protected override int RefreshMs => 250;

        [MenuItem("Window/AGES/Sky/Sky Debugger")]
        public static void OpenMenu() => Open();

        [AgesTool(SkySystem.Package, "Sky Debugger", Description = "Look-up tables, froxel slices and GPU timings", Order = 1)]
        public static SkyDebugWindow Open()
        {
            var w = GetWindow<SkyDebugWindow>();
            w.titleContent = new GUIContent("Sky Debugger");
            w.minSize = new Vector2(480, 360);
            return w;
        }

        static readonly string[] s_Textures =
        {
            "Transmittance LUT", "Multi-scattering LUT", "Sky-view LUT", "Aerial perspective volume",
            "Fog volume (integrated)", "Fog light scattering", "Fog for transparents",
        };
        static readonly string[] s_Timings = { "AGES Sky LUTs", "AGES Sky Fog Volumes", "AGES Sky Composite", "AGES Sky Ambient" };

        [SerializeField] int _texture, _view;
        [SerializeField] float _slice = 0.5f, _scale = 1f;
        [SerializeField] bool _alpha;

        DropdownField _views;
        Image _image;
        Slider _sliceSlider;
        StatsPanel _stats;
        Material _material;
        RenderTexture _preview;
        readonly List<(string name, AgesSkyEnvironment.ViewState state)> _found = new List<(string, AgesSkyEnvironment.ViewState)>();
        Recorder[] _recorders;

        protected override void BuildContent(VisualElement content)
        {
            _views = new DropdownField("Camera");
            _views.RegisterValueChangedCallback(_ => { _view = _views.index; Refresh(); });
            content.Add(_views);

            var pick = new DropdownField("Texture", s_Textures.ToList(), Mathf.Clamp(_texture, 0, s_Textures.Length - 1));
            pick.RegisterValueChangedCallback(_ => { _texture = pick.index; Refresh(); });
            content.Add(pick);

            _sliceSlider = new Slider("Depth slice", 0f, 1f) { value = _slice, showInputField = true };
            _sliceSlider.RegisterValueChangedCallback(e => { _slice = e.newValue; Refresh(); });
            content.Add(_sliceSlider);
            var scale = new Slider("Brightness", 0.01f, 100f) { value = _scale, showInputField = true };
            scale.RegisterValueChangedCallback(e => { _scale = e.newValue; Refresh(); });
            content.Add(scale);
            var alpha = new Toggle("Show alpha (transmittance)") { value = _alpha };
            alpha.RegisterValueChangedCallback(e => { _alpha = e.newValue; Refresh(); });
            content.Add(alpha);

            var split = new VisualElement();
            split.AddToClassList("ages-row");
            split.AddToClassList("ages-grow");
            split.style.alignItems = Align.Stretch;
            _image = new Image { scaleMode = ScaleMode.StretchToFill };
            _image.AddToClassList("ages-grow");
            _image.style.minHeight = 200;
            split.Add(_image);
            _stats = new StatsPanel();
            _stats.style.width = 260;
            split.Add(_stats);
            content.Add(split);
        }

        void OnEnable()
        {
            titleContent = new GUIContent("Sky Debugger");
            _recorders = s_Timings.Select(n =>
            {
                var r = Recorder.Get(n);
                r.enabled = true;
                return r;
            }).ToArray();
        }

        void OnDisable()
        {
            if (_recorders != null)
                foreach (var r in _recorders)
                    r.enabled = false;
            if (_material != null) DestroyImmediate(_material);
            if (_preview != null) DestroyImmediate(_preview);
        }

        protected override void OnRefresh()
        {
            if (_stats == null) return;
            var env = AgesSkyEnvironment.Active;
            _found.Clear();
            if (env != null)
                foreach (var (owner, kind, state) in env.Views)
                    if (state.Gpu != null)
                        _found.Add((kind == AgesSkyH.AGES_SKY_VIEW_SKY_CAPTURE ? "Ambient capture"
                            : owner is Object o && o != null ? o.name : "camera", state));

            var issues = new List<AgesIssue>();
            if (env == null) issues.Add(AgesIssue.Info("There is no sky in the scene."));
            else
            {
                issues.AddRange(SkyIssues.Setup(env));
                if (_found.Count == 0) issues.Add(AgesIssue.Info("No camera has drawn the sky yet: open a Scene or Game view."));
            }
            Issues.Set(issues);

            _views.choices = _found.Select(f => f.name).ToList();
            _view = Mathf.Clamp(_view, 0, Mathf.Max(_found.Count - 1, 0));
            _views.SetValueWithoutNotify(_found.Count > 0 ? _found[_view].name : "");
            if (_found.Count == 0)
            {
                _image.image = null;
                return;
            }

            var s = _found[_view].state;
            var gpu = (SkyViewGpu)s.Gpu;
            RenderTexture source = _texture switch
            {
                0 => gpu.Transmittance,
                1 => gpu.MultiScattering,
                2 => gpu.ViewLut,
                3 => gpu.ApVolume,
                4 => gpu.FogVolume,
                5 => gpu.FogScattering[gpu.Current],
                _ => gpu.Translucency,
            };
            bool volume = source != null && source.dimension == TextureDimension.Tex3D;
            _sliceSlider.style.display = volume ? DisplayStyle.Flex : DisplayStyle.None;
            Show(source, volume);

            var o2 = s.Output;
            _stats.Set("Texture", source != null ? $"{source.width}×{source.height}" + (volume ? $"×{source.volumeDepth}" : "") : "not computed");
            _stats.Set("Passes", PassNames(o2.passes));
            _stats.Set("LUT version", o2.lut_version.ToString());
            _stats.Set("Local fog volumes", o2.fog_volume_count.ToString());
            _stats.Set("Frame", s.Frame.ToString());
            _stats.Set("Pre-exposure", env.PreExposure.ToString("G4"));
            for (int i = 0; i < s_Timings.Length; i++)
            {
                var r = _recorders[i];
                _stats.Set(s_Timings[i].Replace("AGES Sky ", "GPU "),
                    r.isValid && r.gpuElapsedNanoseconds > 0 ? $"{r.gpuElapsedNanoseconds / 1e6:F2} ms" : "–");
            }
        }

        static string PassNames(uint passes)
        {
            string[] names = { "sky view", "AP volume", "sky", "aerial perspective", "height fog", "volumetric fog",
                               "cloud shadow", "cloud shadow 2", "cloud sky AO", "clouds", "local fog", "second light" };
            return string.Join(", ", names.Where((_, i) => (passes & (1u << i)) != 0));
        }

        void Show(RenderTexture source, bool volume)
        {
            if (source == null)
            {
                _image.image = null;
                return;
            }
            if (_material == null)
            {
                var shader = Shader.Find("Hidden/AGES/Sky/Debug");
                if (shader == null) return;
                _material = CoreUtils.CreateEngineMaterial(shader);
            }
            if (_preview == null)
                _preview = new RenderTexture(512, 320, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.Linear)
                    { hideFlags = HideFlags.HideAndDontSave };
            CoreUtils.SetKeyword(_material, "AGES_SKY_DEBUG_VOLUME", volume);
            _material.SetTexture(volume ? "_AgesSkyDebugVolume" : "_AgesSkyDebugTex", source);
            _material.SetFloat("_AgesSkyDebugSlice", _slice);
            _material.SetFloat("_AgesSkyDebugScale", _scale);
            _material.SetFloat("_AgesSkyDebugAlpha", _alpha ? 1f : 0f);
            var active = RenderTexture.active;
            Graphics.Blit(null, _preview, _material, 0);
            RenderTexture.active = active;
            _image.image = _preview;
            _image.MarkDirtyRepaint();
        }
    }
}
