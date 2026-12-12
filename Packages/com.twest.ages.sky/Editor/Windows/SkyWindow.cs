// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Sky.Components;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Sky.Editor
{
    // The generated structs of the same names live in Ages.Sky: these are the components.
    using AgesSkyAtmosphere = Ages.Sky.Components.AgesSkyAtmosphere;
    using AgesSkyLight = Ages.Sky.Components.AgesSkyLight;

    /// <summary>The sky at a glance: time of day, the look, quality and exposure.</summary>
    [AgesCapture(560, 720, Name = "sky")]
    public sealed class SkyWindow : AgesWindow
    {
        protected override string SystemName => SkySystem.Name;
        protected override string SystemPackage => SkySystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.sky/Documentation~/index.md";
        protected override int RefreshMs => 250;

        [MenuItem("Window/AGES/Sky/Sky %#k")]
        [AgesTool(SkySystem.Package, "Sky", Description = "Time of day, looks, quality and exposure")]
        public static SkyWindow Open()
        {
            var w = GetWindow<SkyWindow>();
            w.titleContent = new GUIContent("Sky");
            w.minSize = new Vector2(360, 420);
            return w;
        }

        [SerializeField] float _latitude = 45f;
        [SerializeField] float _hoursPerSecond = 1f;
        Slider _hours, _elevation, _azimuth;
        Toggle _play;
        Label _noSky;
        VisualElement _body;
        EnumField _quality, _exposure;
        FloatField _ev;
        double _lastPlay;

        static AgesSkyLight Sun => SkyRegistry<AgesSkyLight>.All.FirstOrDefault(l => l != null && l.index == 0);

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView();
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);

            _noSky = new Label("There is no sky in the scene.");
            scroll.Add(_noSky);
            var create = new Button(() => { SkySetup.CreateDefaultSky(); Refresh(); })
            {
                text = "Create default sky",
                tooltip = "Atmosphere, height fog, a sun and the URP renderer feature",
            };
            scroll.Add(create);

            _body = new VisualElement();
            scroll.Add(_body);

            var time = new AgesSection("Time of day", "ages.sky.window.time");
            _hours = new Slider("Hour", 0f, 24f) { showInputField = true };
            _hours.RegisterValueChangedCallback(e => SetSun(SunPath.LightRotation(e.newValue, _latitude)));
            time.Add(_hours);
            var latitude = new Slider("Latitude", -80f, 80f) { value = _latitude, showInputField = true };
            latitude.RegisterValueChangedCallback(e =>
            {
                _latitude = e.newValue;
                SetSun(SunPath.LightRotation(_hours.value, _latitude));
            });
            time.Add(latitude);
            _elevation = new Slider("Elevation (°)", -20f, 90f) { showInputField = true };
            _azimuth = new Slider("Azimuth (°)", 0f, 360f) { showInputField = true };
            _elevation.RegisterValueChangedCallback(e => SetSun(Quaternion.Euler(e.newValue, _azimuth.value + 180f, 0f)));
            _azimuth.RegisterValueChangedCallback(e => SetSun(Quaternion.Euler(_elevation.value, e.newValue + 180f, 0f)));
            time.Add(_elevation);
            time.Add(_azimuth);
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            _play = new Toggle("Animate") { tooltip = "Move the sun while this is on (Space in this window)" };
            _play.RegisterValueChangedCallback(_ => _lastPlay = EditorApplication.timeSinceStartup);
            row.Add(_play);
            var speed = new FloatField("Hours per second") { value = _hoursPerSecond };
            speed.RegisterValueChangedCallback(e => _hoursPerSecond = e.newValue);
            speed.AddToClassList("ages-grow");
            row.Add(speed);
            time.Add(row);
            _body.Add(time);

            var look = new AgesSection("Look", "ages.sky.window.look");
            var presets = new VisualElement();
            presets.AddToClassList("ages-row");
            presets.style.flexWrap = Wrap.Wrap;
            foreach (SkyPresetKind kind in System.Enum.GetValues(typeof(SkyPresetKind)))
                presets.Add(new Button(() => Apply(kind)) { text = ObjectNames.NicifyVariableName(kind.ToString()) });
            look.Add(presets);
            var asset = new ObjectField("Preset asset") { objectType = typeof(AgesSkyPreset), allowSceneObjects = false };
            asset.RegisterValueChangedCallback(e =>
            {
                if (e.newValue is AgesSkyPreset p) Apply(p);
            });
            look.Add(asset);
            look.Add(new Button(PasteImportWindow.Open) { text = "Paste component text…", tooltip = "Read settings copied as Key=Value lines" });
            _body.Add(look);

            var render = new AgesSection("Rendering", "ages.sky.window.render");
            _quality = new EnumField("Quality preset", SkyQualityPreset.Desktop);
            _quality.RegisterValueChangedCallback(e => Edit("Sky quality", env => env.qualityPreset = (SkyQualityPreset)e.newValue));
            render.Add(_quality);
            _exposure = new EnumField("Exposure", SkyExposureMode.Fixed);
            _exposure.RegisterValueChangedCallback(e => Edit("Sky exposure", env => env.exposureMode = (SkyExposureMode)e.newValue));
            render.Add(_exposure);
            _ev = new FloatField("EV100");
            _ev.RegisterValueChangedCallback(e => Edit("Sky exposure", env => env.ev100 = e.newValue));
            render.Add(_ev);
            _body.Add(render);

            var add = new AgesSection("Add to the scene", "ages.sky.window.add");
            add.Add(new Button(() => EditorApplication.ExecuteMenuItem("GameObject/AGES/Sky/Local Fog Volume")) { text = "Local fog volume" });
            add.Add(new Button(() => EditorApplication.ExecuteMenuItem("GameObject/AGES/Sky/Volumetric Clouds")) { text = "Volumetric clouds" });
            add.Add(new Button(SkyDebugWindow.OpenMenu) { text = "Open the sky debugger" });
            _body.Add(add);

            content.RegisterCallback<KeyDownEvent>(e =>
            {
                if (e.keyCode != KeyCode.Space) return;
                _play.value = !_play.value;
                e.StopPropagation();
            });
        }

        void OnEnable()
        {
            titleContent = new GUIContent("Sky");
            EditorApplication.update += Animate;
        }

        void OnDisable() => EditorApplication.update -= Animate;

        void Animate()
        {
            if (_play == null || !_play.value || _hours == null) return;
            double now = EditorApplication.timeSinceStartup;
            float dt = Mathf.Min((float)(now - _lastPlay), 0.1f);
            if (dt < 1f / 60f) return;
            _lastPlay = now;
            _hours.value = Mathf.Repeat(_hours.value + dt * _hoursPerSecond, 24f);
        }

        void SetSun(Quaternion rotation)
        {
            var sun = Sun;
            if (sun == null) return;
            Undo.RecordObject(sun.transform, "Sun position");
            sun.transform.rotation = rotation;
            SceneView.RepaintAll();
            EditorApplication.QueuePlayerLoopUpdate();
            ShowSun();
        }

        void ShowSun()
        {
            var sun = Sun;
            if (sun == null) return;
            var d = sun.DirectionToLight;
            _elevation.SetValueWithoutNotify(Mathf.Asin(Mathf.Clamp(d.y, -1f, 1f)) * Mathf.Rad2Deg);
            _azimuth.SetValueWithoutNotify(Mathf.Repeat(Mathf.Atan2(d.x, d.z) * Mathf.Rad2Deg, 360f));
        }

        static void Edit(string name, System.Action<AgesSkyEnvironment> change)
        {
            var env = AgesSkyEnvironment.Active;
            if (env == null) return;
            Undo.RecordObject(env, name);
            change(env);
            EditorUtility.SetDirty(env);
            SceneView.RepaintAll();
        }

        /// <summary>Copies a built-in look onto the scene's sky, with undo.</summary>
        public static void Apply(SkyPresetKind kind)
        {
            var preset = CreateInstance<AgesSkyPreset>();
            preset.basedOn = kind;
            preset.FillFromBuiltIn();
            Apply(preset);
            DestroyImmediate(preset);
        }

        public static void Apply(AgesSkyPreset preset)
        {
            var a = SkyRegistry<AgesSkyAtmosphere>.First;
            var f = SkyRegistry<AgesHeightFog>.First;
            var c = SkyRegistry<AgesVolumetricClouds>.First;
            var targets = new Object[] { a, f, c }.Where(o => o != null).ToArray();
            if (targets.Length == 0)
            {
                Debug.LogWarning("[ages:sky] There is no sky in the scene to apply a preset to.");
                return;
            }
            Undo.RecordObjects(targets, "Apply sky preset");
            preset.ApplyTo(a, f, c);
            foreach (var t in targets) EditorUtility.SetDirty(t);
            SceneView.RepaintAll();
        }

        protected override void OnRefresh()
        {
            if (_body == null) return;
            var env = AgesSkyEnvironment.Active;
            _noSky.style.display = env == null ? DisplayStyle.Flex : DisplayStyle.None;
            _noSky.parent.ElementAt(1).style.display = _noSky.style.display;
            _body.style.display = env == null ? DisplayStyle.None : DisplayStyle.Flex;

            var issues = new List<AgesIssue>();
            if (env != null)
            {
                issues.AddRange(SkyIssues.Setup(env));
                if (Sun == null)
                    issues.Add(AgesIssue.Warning("No light is the sky's sun.").WithFix("Use the scene's sun", SkySetup.CreateDefaultSky));
                _quality.SetValueWithoutNotify(env.qualityPreset);
                _quality.SetEnabled(env.quality == null);
                _exposure.SetValueWithoutNotify(env.exposureMode);
                _ev.SetValueWithoutNotify(env.ev100);
                _ev.style.display = env.exposureMode == SkyExposureMode.Physical ? DisplayStyle.Flex : DisplayStyle.None;
                if (!_play.value)
                {
                    ShowSun();
                    var sun = Sun;
                    if (sun != null && _hours.focusController?.focusedElement == null)
                        _hours.SetValueWithoutNotify(SunPath.Hours(sun.DirectionToLight));
                }
            }
            Issues.Set(issues);
        }
    }
}
