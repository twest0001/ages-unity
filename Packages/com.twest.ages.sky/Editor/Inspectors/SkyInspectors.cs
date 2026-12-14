// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Sky.Components;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Sky.Editor
{
    // The generated structs of the same names live in Ages.Sky: these are the components.
    using AgesSkyAtmosphere = Ages.Sky.Components.AgesSkyAtmosphere;
    using AgesSkyLight = Ages.Sky.Components.AgesSkyLight;
    using AgesSkyQuality = Ages.Sky.Components.AgesSkyQuality;

    static class SkyIssues
    {
        /// <summary>Problems that stop any sky from showing.</summary>
        public static IEnumerable<AgesIssue> Setup(Object context)
        {
            if (!SkySystem.TryGetBackend(out _))
                yield return AgesIssue.Error("The ages_sky library is not usable: " + SkySystem.Error, context);
            if (SkySetup.ActiveUrp == null)
                yield return AgesIssue.Error("The sky needs the Universal Render Pipeline: assign a URP asset in Project Settings > Graphics.", context);
            else if (!SkySetup.FeatureInstalled)
                yield return AgesIssue.Error("The active URP renderer has no AGES Sky feature: nothing is drawn.", context)
                    .WithFix("Add feature", SkySetup.InstallFeature);
        }

        public static IEnumerable<AgesIssue> NeedsEnvironment(Component c)
        {
            if (AgesSkyEnvironment.Active == null)
                yield return AgesIssue.Error("There is no Sky Environment in the scene, so this has no effect.", c)
                    .WithFix("Add one", () => Undo.AddComponent<AgesSkyEnvironment>(c.gameObject));
        }

        public static IEnumerable<AgesIssue> OnlyOne<T>(T c) where T : MonoBehaviour
        {
            if (c.isActiveAndEnabled && SkyRegistry<T>.First != null && SkyRegistry<T>.First != c)
                yield return AgesIssue.Warning($"'{SkyRegistry<T>.First.name}' is used; a scene has one {ObjectNames.NicifyVariableName(typeof(T).Name)}.", c);
        }

        public static Button Button(string text, string tooltip, System.Action action)
        {
            var b = new Button(action) { text = text, tooltip = tooltip };
            return b;
        }
    }

    /// <summary>Inspector of a sky component: its fields, a reset button and inline checks.</summary>
    abstract class SkyComponentInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            header.Add(SkyIssues.Button("Defaults", "Replace every value with the library's defaults", () =>
            {
                foreach (var t in targets.Cast<SkyBehaviour>())
                {
                    Undo.RecordObject(t, "Reset sky settings");
                    t.ResetToDefaults();
                    EditorUtility.SetDirty(t);
                }
                serializedObject.Update();
            }));
        }

        /// <summary>The fields of a nested settings object, flat.</summary>
        protected void Settings(VisualElement body, string path)
        {
            SkyLabels.Hook(body);
            var root = serializedObject.FindProperty(path);
            var end = root.GetEndProperty();
            var it = root.Copy();
            bool enter = true;
            while (it.NextVisible(enter) && !SerializedProperty.EqualContents(it, end))
            {
                enter = false;
                var field = new PropertyField(it.Copy());
                field.Bind(serializedObject);
                body.Add(field);
            }
        }
    }

    [CustomEditor(typeof(AgesSkyEnvironment)), CanEditMultipleObjects]
    sealed class AgesSkyEnvironmentInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header) =>
            header.Add(SkyIssues.Button("Sky window", "Time of day, presets and debug views", () => SkyWindow.Open()));

        protected override void BuildBody(VisualElement body)
        {
            var quality = new AgesSection("Quality", "ages.sky.env.quality");
            quality.Add(Field("quality"));
            quality.Add(Field("qualityPreset"));
            body.Add(quality);

            var exposure = new AgesSection("Exposure", "ages.sky.env.exposure");
            exposure.Add(Field("exposureMode"));
            var ev = Field("ev100", "EV100");
            exposure.Add(ev);
            exposure.Add(Field("exposureCompensation", "Compensation"));
            var mode = serializedObject.FindProperty("exposureMode");
            ev.TrackPropertyValue(mode, p => ev.style.display = p.enumValueIndex == 1 ? DisplayStyle.Flex : DisplayStyle.None);
            ev.style.display = mode.enumValueIndex == 1 ? DisplayStyle.Flex : DisplayStyle.None;
            body.Add(exposure);

            var light = new AgesSection("Lighting the scene", "ages.sky.env.light");
            light.Add(Field("driveAmbient", "Ambient from sky"));
            light.Add(Field("driveReflections", "Reflections from sky"));
            light.Add(Field("keepSkybox", "Keep skybox behind"));
            light.Add(Field("cloudShadowsOnSurfaces", "Cloud shadows on surfaces"));
            body.Add(light);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var env = (AgesSkyEnvironment)target;
            foreach (var i in SkyIssues.Setup(env)) yield return i;
            foreach (var i in SkyIssues.OnlyOne(env)) yield return i;
            var sun = SkyRegistry<AgesSkyLight>.First;
            if (sun == null)
            {
                yield return AgesIssue.Warning("No light is the sky's sun (add AgesSkyLight to a directional light).", env)
                    .WithFix("Use the scene's sun", SkySetup.CreateDefaultSky);
            }
            else if (sun.settings.illuminanceLux > 0f)
            {
                bool physical = env.exposureMode == SkyExposureMode.Physical;
                if (physical && sun.settings.illuminanceLux < 1000f)
                    yield return AgesIssue.Warning($"Physical exposure with a {sun.settings.illuminanceLux:0} lx sun renders nearly black.", sun)
                        .At("exposureMode");
                if (!physical && sun.settings.illuminanceLux >= 1000f)
                    yield return AgesIssue.Warning($"A {sun.settings.illuminanceLux:0} lx sun needs physical exposure, or it burns out.", sun)
                        .WithFix("Use EV100 15", () =>
                        {
                            Undo.RecordObject(env, "Physical exposure");
                            env.exposureMode = SkyExposureMode.Physical;
                            env.ev100 = 15f;
                        }).At("exposureMode");
            }
        }
    }

    [CustomEditor(typeof(AgesSkyAtmosphere)), CanEditMultipleObjects]
    sealed class AgesSkyAtmosphereInspector : SkyComponentInspector
    {
        protected override void BuildBody(VisualElement body) => Settings(body, "settings");

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesSkyAtmosphere)target;
            foreach (var i in SkyIssues.NeedsEnvironment(c)) yield return i;
            foreach (var i in SkyIssues.OnlyOne(c)) yield return i;
        }
    }

    [CustomEditor(typeof(AgesHeightFog)), CanEditMultipleObjects]
    sealed class AgesHeightFogInspector : SkyComponentInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var note = new Label("The fog's base height is this object's height.");
            note.AddToClassList("ages-muted");
            body.Add(note);
            Settings(body, "settings");
            body.Add(Field("inscatteringCubemap"));
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesHeightFog)target;
            foreach (var i in SkyIssues.NeedsEnvironment(c)) yield return i;
            foreach (var i in SkyIssues.OnlyOne(c)) yield return i;
            foreach (var i in SkyHazeCheck.For(c)) yield return i;
            foreach (var i in SkyLateFogCheck.For(c)) yield return i;
        }
    }

    [CustomEditor(typeof(AgesVolumetricClouds)), CanEditMultipleObjects]
    sealed class AgesVolumetricCloudsInspector : SkyComponentInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var note = new Label("Drawn in the Game and Scene views. They are not part of the ambient light and reflection capture.");
            note.AddToClassList("ages-muted");
            note.style.whiteSpace = WhiteSpace.Normal;
            body.Add(note);
            var level = Field("cloudQuality", "Cloud quality");
            body.Add(level);
            var filter = Field("noiseFilter", "Noise filter");
            body.Add(filter);
            // A level brings its own filter strength; the slider can be moved afterwards.
            var last = serializedObject.FindProperty("cloudQuality").enumValueIndex;
            level.RegisterValueChangeCallback(e =>
            {
                int index = serializedObject.FindProperty("cloudQuality").enumValueIndex;
                if (index == last) return;
                last = index;
                var quality = (SkyCloudQuality)index;
                var property = serializedObject.FindProperty("noiseFilter");
                if (quality == SkyCloudQuality.FromQualitySettings) return;
                property.floatValue = SkyCloudQualityMap.FilterFor(quality);
                serializedObject.ApplyModifiedProperties();
            });
            Settings(body, "settings");
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesVolumetricClouds)target;
            foreach (var i in SkyIssues.NeedsEnvironment(c)) yield return i;
            foreach (var i in SkyIssues.OnlyOne(c)) yield return i;
            var env = AgesSkyEnvironment.Active;
            if (env != null && env.IsReady && (env.QualityBlock.features & AgesSkyH.AGES_SKY_FEATURE_CLOUDS) == 0)
                yield return AgesIssue.Warning("The quality settings turn clouds off, so none are drawn. Turn on Clouds in the quality asset's features.", c);
        }
    }

    [CustomEditor(typeof(AgesLocalFogVolume)), CanEditMultipleObjects]
    sealed class AgesLocalFogVolumeInspector : SkyComponentInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var radius = new Label();
            radius.AddToClassList("ages-muted");
            body.Add(radius);
            void Show() => radius.text = target is AgesLocalFogVolume v
                ? $"Radius {v.RadiusMeters:0.#} m (set by the object's scale)" : "";
            Show();
            radius.schedule.Execute(Show).Every(200);
            Settings(body, "settings");
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesLocalFogVolume)target;
            foreach (var i in SkyIssues.NeedsEnvironment(c)) yield return i;
        }

        void OnSceneGUI()
        {
            var v = (AgesLocalFogVolume)target;
            var t = v.transform;
            Handles.color = new Color(0.55f, 0.75f, 1f, 0.9f);
            EditorGUI.BeginChangeCheck();
            float radius = Handles.RadiusHandle(t.rotation, t.position, v.RadiusMeters);
            if (EditorGUI.EndChangeCheck() && v.RadiusMeters > 1e-4f)
            {
                Undo.RecordObject(t, "Resize fog volume");
                t.localScale *= Mathf.Max(radius, 0.05f) / v.RadiusMeters;
            }
        }

        [DrawGizmo(GizmoType.NonSelected | GizmoType.Pickable)]
        static void Gizmo(AgesLocalFogVolume v, GizmoType type)
        {
            Gizmos.color = new Color(0.55f, 0.75f, 1f, 0.25f);
            Gizmos.DrawWireSphere(v.transform.position, v.RadiusMeters);
        }
    }

    [CustomEditor(typeof(AgesSkyLight)), CanEditMultipleObjects]
    sealed class AgesSkyLightInspector : SkyComponentInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("index"));
            body.Add(Field("driveLight", "Drive the Light"));

            var presets = new VisualElement();
            presets.AddToClassList("ages-row");
            presets.Add(SkyIssues.Button("Default sun (10 lx)", "Matches URP's default exposure", () => Illuminance(10f)));
            presets.Add(SkyIssues.Button("Physical sun (120 000 lx)", "With physical exposure (EV100 about 15)", () => Illuminance(120000f)));
            presets.Add(SkyIssues.Button("Moon", "A dim, bluish second light", Moon));
            body.Add(presets);

            var reading = new Label();
            reading.AddToClassList("ages-muted");
            body.Add(reading);
            void Show()
            {
                var env = AgesSkyEnvironment.Active;
                var l = target as AgesSkyLight;
                if (env == null || l == null || !env.IsReady) { reading.text = ""; return; }
                var r = env.LightResult(l.index);
                reading.text = $"Through the atmosphere: ({r.transmittance.r:0.00}, {r.transmittance.g:0.00}, {r.transmittance.b:0.00}), " +
                               $"at the ground {r.ground_illuminance_lux.g:0.##} lx";
            }
            reading.schedule.Execute(Show).Every(200);

            Settings(body, "settings");
        }

        void Illuminance(float lux)
        {
            foreach (var l in targets.Cast<AgesSkyLight>())
            {
                Undo.RecordObject(l, "Set sun illuminance");
                l.settings.illuminanceLux = lux;
                l.MarkDirty();
                EditorUtility.SetDirty(l);
            }
            serializedObject.Update();
        }

        void Moon()
        {
            foreach (var l in targets.Cast<AgesSkyLight>())
            {
                Undo.RecordObject(l, "Make moon");
                l.index = 1;
                l.settings.illuminanceLux = 0.05f;
                l.settings.color = new Color(0.75f, 0.82f, 1f);
                l.settings.discHalfApexAngleDeg = 0.26f;
                l.MarkDirty();
                EditorUtility.SetDirty(l);
            }
            serializedObject.Update();
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesSkyLight)target;
            foreach (var i in SkyIssues.NeedsEnvironment(c)) yield return i;
            if (c.Light != null && c.Light.type != LightType.Directional)
                yield return AgesIssue.Error("The sky's sun must be a directional light.", c)
                    .WithFix("Make directional", () =>
                    {
                        Undo.RecordObject(c.Light, "Directional light");
                        c.Light.type = LightType.Directional;
                    });
            if (SkyRegistry<AgesSkyLight>.All.Any(o => o != c && o != null && o.index == c.index))
                yield return AgesIssue.Warning($"Another light also has index {c.index}; the first one enabled is used.", c).At("index")
                    .WithFix($"Use index {1 - c.index}", () => AgesUndo.Modify(c, "Set light index", () => c.index = 1 - c.index));
        }
    }

    [CustomEditor(typeof(AgesSkyQuality)), CanEditMultipleObjects]
    sealed class AgesSkyQualityInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            SkyLabels.Hook(body);
            body.Add(Field("preset"));
            body.Add(Field("customise", "Customise"));
            var values = new VisualElement();
            values.Add(SkyIssues.Button("Copy the preset's values", "Start editing from the preset above", Copy));
            values.Add(Field("settings"));
            body.Add(values);
            body.Add(Field("platformOverrides"));

            var customise = serializedObject.FindProperty("customise");
            void Show(SerializedProperty p) => values.style.display = p.boolValue ? DisplayStyle.Flex : DisplayStyle.None;
            values.TrackPropertyValue(customise, p =>
            {
                Show(p);
                if (p.boolValue && ((AgesSkyQuality)target).settings.features == 0) Copy();
            });
            Show(customise);
        }

        void Copy()
        {
            foreach (var q in targets.Cast<AgesSkyQuality>())
            {
                Undo.RecordObject(q, "Copy quality preset");
                SkySystem.Preset(q.preset, q.settings);
                q.MarkDirty();
                EditorUtility.SetDirty(q);
            }
            serializedObject.Update();
        }
    }

    [CustomEditor(typeof(Ages.Sky.Rendering.AgesSkyRendererFeature))]
    sealed class AgesSkyRendererFeatureInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var note = new Label("Draws the scene's Sky Environment: sky, fog, aerial perspective and the light they give.");
            note.AddToClassList("ages-muted");
            note.style.whiteSpace = WhiteSpace.Normal;
            body.Add(note);
            var shaders = new AgesSection("Shaders", "ages.sky.feature.shaders", false);
            shaders.Add(Field("shaders"));
            body.Add(shaders);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (!((Ages.Sky.Rendering.AgesSkyRendererFeature)target).shaders.IsComplete)
                yield return AgesIssue.Error("A shader reference is missing: reimport the AGES Sky package, or assign the shaders on the feature.", target);
        }
    }

    [CustomEditor(typeof(AgesSkyPreset)), CanEditMultipleObjects]
    sealed class AgesSkyPresetInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header) =>
            header.Add(SkyIssues.Button("Apply to scene", "Copy this look onto the scene's sky", () => SkyWindow.Apply((AgesSkyPreset)target)));

        protected override void BuildBody(VisualElement body)
        {
            SkyLabels.Hook(body);
            body.Add(Field("basedOn"));
            body.Add(SkyIssues.Button("Fill from built-in", "Replace the values with the built-in look above", () =>
            {
                foreach (var p in targets.Cast<AgesSkyPreset>())
                {
                    Undo.RecordObject(p, "Fill sky preset");
                    p.FillFromBuiltIn();
                    EditorUtility.SetDirty(p);
                }
                serializedObject.Update();
            }));
            foreach (var (include, block) in new[] { ("includeAtmosphere", "atmosphere"), ("includeFog", "fog"), ("includeClouds", "clouds") })
            {
                body.Add(Field(include));
                body.Add(Field(block));
            }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (!((AgesSkyPreset)target).EnsureFilled())
                yield return AgesIssue.Error("The preset has no values because the sky library did not load: restart Unity, and see the Sky Debugger for the load error.", target);
        }
    }
}
