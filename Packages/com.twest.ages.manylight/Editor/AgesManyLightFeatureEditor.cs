// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine.UIElements;

namespace Ages.ManyLight.Editor
{
    [CustomEditor(typeof(AgesManyLightRendererFeature))]
    public sealed class AgesManyLightFeatureEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var settings = new AgesSection("Quality", "manylight.quality");
            settings.Add(Field("quality"));
            body.Add(settings);

            var shaders = new AgesSection("Shaders", "manylight.shaders", false);
            foreach (var name in new[] { "lightCells", "classify", "sampleLights", "traceScreen", "traceRays",
                                         "lightHistory", "resolve", "temporal", "spatial", "composite" })
                shaders.Add(Field(name));
            body.Add(shaders);
        }

        protected override IEnumerable<AgesIssue> Validate(UnityEngine.Object target) => AgesManyLightSetupCheck.Issues();
    }

    [CustomEditor(typeof(AgesManyLightSource)), CanEditMultipleObjects]
    public sealed class AgesManyLightSourceEditor : AgesInspector
    {
    }
}
