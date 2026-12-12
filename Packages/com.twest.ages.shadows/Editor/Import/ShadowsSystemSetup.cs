// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Shadows.Editor
{
    /// <summary>The Hub's Set up for virtual shadow maps: the renderer feature, rendering layers and a shadowed sun.</summary>
    public sealed class ShadowsSystemSetup : IAgesSystemSetup
    {
        public string Package => "com.twest.ages.shadows";

        public IEnumerable<AgesSetupStep> Steps()
        {
            yield return new AgesSetupStep
            {
                Name = "Virtual shadow maps feature and layers",
                Detail = "Adds the feature to every renderer of every URP asset (each quality level, PC and Mobile alike) so every Game camera gets it, and turns on Use Rendering Layers.",
                IsDone = () => AgesShadowsSetup.ActivePipeline == null || AgesShadowsSetup.AllPipelines().TrueForAll(a => a.useRenderingLayers) &&
                               AgesShadowsSetup.AllRenderers().TrueForAll(r => AgesShadowsSetup.FindFeature(r) != null),
                Apply = () => AgesShadowsSetup.SetUpScene(),
            };
            yield return new AgesSetupStep
            {
                Name = "Shadowed sun",
                Detail = "Adds a Shadow Light to the scene's main directional light (a sun is made when the scene has none) and static caster hints.",
                SceneScope = true,
                IsDone = () => AgesShadowsSetup.ActivePipeline == null || AgesShadowsSetup.MainDirectionalLight()?.GetComponent<AgesShadowLight>() != null,
                Apply = () =>
                {
                    if (AgesShadowsSetup.MainDirectionalLight() == null) AgesSetupKit.EnsureSun();
                    AgesShadowsSetup.SetUpScene();
                },
            };
        }
    }
}
