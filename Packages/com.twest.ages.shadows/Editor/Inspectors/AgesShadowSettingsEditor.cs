// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Shadows.Editor
{
    [CustomEditor(typeof(AgesShadowSettings))]
    [CanEditMultipleObjects]
    public sealed class AgesShadowSettingsEditor : AgesInspector
    {
        Label _pool, _levels, _renderer;
        ProgressBar _vram;

        AgesShadowSettings Settings => (AgesShadowSettings)target;

        protected override void BuildHeader(VisualElement header)
        {
            var preset = new EnumField("Preset", Settings.quality) { style = { minWidth = 160 } };
            preset.RegisterValueChangedCallback(e =>
            {
                var q = (AgesShadowQuality)e.newValue;
                if (q == AgesShadowQuality.Custom) return;
                foreach (var s in targets.Cast<AgesShadowSettings>()) AgesUndo.Modify(s, "Shadow Quality", () => s.ApplyQuality(q));
                serializedObject.Update();
            });
            header.Add(preset);
        }

        protected override void BuildBody(VisualElement body)
        {
            var pool = new AgesSection("Page pool", "shadows.pool");
            pool.Add(Field("maxPhysicalPages", "Pages"));
            _pool = Muted();
            pool.Add(_pool);
            _vram = new ProgressBar { lowValue = 0, highValue = 100 };
            pool.Add(_vram);
            body.Add(pool);

            var clip = new AgesSection("Clipmap", "shadows.clipmap");
            clip.Add(Field("clipmapFirstLevel", "First level"));
            clip.Add(Field("clipmapLastLevel", "Last level"));
            clip.Add(Field("markCoarsePages", "Mark coarse pages"));
            clip.Add(Field("firstCoarseLevel", "First coarse level"));
            clip.Add(Field("lastCoarseLevel", "Last coarse level"));
            _levels = Muted();
            clip.Add(_levels);
            body.Add(clip);

            var filter = new AgesSection("Filtering", "shadows.filter");
            filter.Add(Field("quality"));
            filter.Add(Field("smrtRays", "Rays"));
            filter.Add(Field("smrtSamplesPerRay", "Samples per ray"));
            body.Add(filter);

            var bias = new AgesSection("Bias", "shadows.bias");
            bias.Add(Field("resolutionBias", "Resolution bias"));
            bias.Add(Field("resolutionBiasMoving", "Resolution bias (moving light)"));
            bias.Add(Field("normalBias", "Normal bias"));
            bias.Add(Field("screenRayLength", "Contact ray length"));
            body.Add(bias);

            var cache = new AgesSection("Caching", "shadows.cache");
            cache.Add(Field("caching"));
            cache.Add(Field("staticSeparation", "Separate static casters"));
            cache.Add(Field("hzbCulling", "HZB caster culling"));
            cache.Add(Field("receiverMaskDirectional", "Receiver masks (directional)"));
            cache.Add(Field("receiverMaskLocal", "Receiver masks (local lights)"));
            cache.Add(Field("prefilteredDistant", "Prefiltered distant (experimental)"));
            cache.Add(Field("dynamicResolution", "Dynamic resolution"));
            cache.Add(Field("maxPoolLoad", "Pool load target"));
            cache.Add(Field("framesStaticThreshold", "Frames until static"));
            cache.Add(Field("maxPageAge", "Unused page lifetime (frames)"));
            body.Add(cache);

            var debug = new AgesSection("Debug", "shadows.debug", false);
            debug.Add(Field("debugView", "Debug view"));
            body.Add(debug);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            _renderer = Muted();
            _renderer.AddToClassList("ages-grow");
            row.Add(_renderer);
            var select = new Button(() => Selection.activeObject = AgesShadowsSetup.ActiveRenderer()) { text = "Select renderer" };
            row.Add(select);
            body.Add(row);

            body.TrackSerializedObjectValue(serializedObject, _ => UpdateEstimates());
            UpdateEstimates();
        }

        static Label Muted()
        {
            var l = new Label { style = { whiteSpace = WhiteSpace.Normal } };
            l.AddToClassList("ages-muted");
            return l;
        }

        void UpdateEstimates()
        {
            var s = Settings;
            long bytes = s.PoolBytes;
            _pool.text = $"{StatsPanel.Bytes(bytes)} of GPU memory ({s.maxPhysicalPages} pages of 128×128 texels" +
                         (s.caching && s.staticSeparation ? ", dynamic and static slices)" : ")");
            float vram = Mathf.Max(1, SystemInfo.graphicsMemorySize);
            _vram.value = 100f * bytes / (vram * 1024 * 1024);
            _vram.title = $"{_vram.value:0.#}% of {vram / 1024:0.#} GiB VRAM";
            _levels.text = $"Radius {Radius(s.clipmapFirstLevel)} to {Radius(s.clipmapLastLevel)} " +
                           $"({s.clipmapLastLevel - s.clipmapFirstLevel + 1} levels)" +
                           (s.markCoarsePages ? $"; always marked {Radius(s.firstCoarseLevel)} to {Radius(s.lastCoarseLevel)}" : "");
            var data = AgesShadowsSetup.ActiveRenderer();
            _renderer.text = data == null ? "Renderer: no URP renderer active"
                : AgesShadowsSetup.FindFeature(data) != null ? $"● Feature on '{data.name}'" : $"○ Feature missing on '{data.name}'";
        }

        static string Radius(int level)
        {
            float r = AgesShadowSettings.LevelRadius(level);
            return r >= 1000 ? $"{r / 1000:0.##} km" : $"{r:0.##} m";
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) =>
            AgesShadowsSetup.Validate((AgesShadowSettings)target, scene: false);
    }
}
