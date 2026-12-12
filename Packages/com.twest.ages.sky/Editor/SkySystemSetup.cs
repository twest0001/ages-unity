// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using Ages.Sky.Components;

namespace Ages.Sky.Editor
{
    using AgesSkyLight = Ages.Sky.Components.AgesSkyLight;

    /// <summary>The Hub's Set up for the sky: the renderer feature, then a sky object and a sun that drives it.</summary>
    public sealed class SkySystemSetup : IAgesSystemSetup
    {
        public string Package => "com.twest.ages.sky";

        public IEnumerable<AgesSetupStep> Steps()
        {
            yield return AgesSetupKit.RendererFeature("AgesSkyRendererFeature", "Sky");
            yield return new AgesSetupStep
            {
                Name = "Sky and sun",
                Detail = "Adds a sky (atmosphere, height fog) and makes the scene's directional light its sun; a sun is made when the scene has none.",
                SceneScope = true,
                IsDone = () => AgesSkyEnvironment.Active != null && SkyRegistry<AgesSkyLight>.First != null,
                Apply = () => SkySetup.CreateDefaultSky(),
            };
        }
    }
}
